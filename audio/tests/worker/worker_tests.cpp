// Spec: audio-worker. Behaviour changes go through it.
#include "common/wait_until.h"
#include "worker/worker.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

using namespace ngen::audio;
using namespace std::chrono_literals;
using ngen::audio::test::waitUntil;

namespace
{
    std::unique_ptr<Worker> makeWorker()
    {
        auto worker = Worker::create();
        EXPECT_TRUE(worker.has_value());
        return std::move(*worker);
    }

    // A list appended to from more than one thread.
    class SharedList
    {
    public:
        void append(const int value)
        {
            const std::lock_guard lock(mutex_);
            values_.push_back(value);
        }

        [[nodiscard]] std::vector<int> values() const
        {
            const std::lock_guard lock(mutex_);
            return values_;
        }

    private:
        mutable std::mutex mutex_;
        std::vector<int> values_;
    };

    // Submits a job of `owner` and waits until its work has run. Jobs run in order and a job's
    // completion is queued before the next job starts, so every job submitted before it has then
    // finished and has its completion waiting.
    void drain(Worker &worker, JobOwner &owner)
    {
        std::atomic<bool> ran{false};
        worker.submit(owner, [&ran] { ran = true; }, [] {});
        ASSERT_TRUE(waitUntil([&ran] { return ran.load(); }));
    }

    // Counts its calls, and records whether any ran off the worker thread or overlapped another.
    class CountingRefillable final : public Refillable
    {
    public:
        void refill() override
        {
            if (inside_.exchange(true))
            {
                overlapped_ = true;
            }
            if (std::this_thread::get_id() == gameThread_)
            {
                onGameThread_ = true;
            }
            ++calls_;
            inside_ = false;
        }

        [[nodiscard]] int calls() const
        {
            return calls_;
        }

        [[nodiscard]] bool overlapped() const
        {
            return overlapped_;
        }

        [[nodiscard]] bool onGameThread() const
        {
            return onGameThread_;
        }

    private:
        const std::thread::id gameThread_ = std::this_thread::get_id();
        std::atomic<int> calls_{0};
        std::atomic<bool> inside_{false};
        std::atomic<bool> overlapped_{false};
        std::atomic<bool> onGameThread_{false};
    };

    // Blocks in its first refill until removal has begun, then takes a while longer to return.
    class SlowRefillable final : public Refillable
    {
    public:
        void refill() override
        {
            if (entered.exchange(true))
            {
                ++laterCalls;
                return;
            }
            inside = true;
            waitUntil([this] { return removing.load(); });
            // Gives a removeRefillable that didn't wait the time to return while this runs.
            std::this_thread::sleep_for(50ms);
            inside = false;
        }

        std::atomic<bool> entered{false};
        std::atomic<bool> inside{false};
        std::atomic<bool> removing{false};
        std::atomic<int> laterCalls{0};
    };

    // Records whether `before`, registered just ahead of it, was ever not refilled between two of its
    // own refills: a pass that skipped `before`.
    class FollowingRefillable final : public Refillable
    {
    public:
        explicit FollowingRefillable(const CountingRefillable &before) : before_(before)
        {
        }

        void refill() override
        {
            const int beforeCalls = before_.calls();
            if (beforeCalls == beforeCallsAtLastRefill_)
            {
                sawBeforeSkipped_ = true;
            }
            beforeCallsAtLastRefill_ = beforeCalls;
            ++calls_;
        }

        [[nodiscard]] int calls() const
        {
            return calls_;
        }

        [[nodiscard]] bool sawBeforeSkipped() const
        {
            return sawBeforeSkipped_;
        }

    private:
        const CountingRefillable &before_;
        int beforeCallsAtLastRefill_ = 0; // worker thread only
        std::atomic<int> calls_{0};
        std::atomic<bool> sawBeforeSkipped_{false};
    };
} // namespace

TEST(Worker, ThreeJobsRunInOrderAndTheirCompletionsRunInOrderWithinOneRunCompleted)
{
    SharedList ran;
    SharedList done;
    JobOwner owner;
    const auto worker = makeWorker();

    for (int job = 1; job <= 3; ++job)
    {
        worker->submit(owner, [&ran, job] { ran.append(job); }, [&done, job] { done.append(job); });
    }
    drain(*worker, owner);

    EXPECT_EQ(ran.values(), (std::vector<int>{1, 2, 3}));
    EXPECT_TRUE(done.values().empty());

    worker->runCompleted();
    EXPECT_EQ(done.values(), (std::vector<int>{1, 2, 3}));
}

TEST(Worker, CompletionRunsOnlyInsideRunCompletedOnTheGameThread)
{
    const auto gameThread = std::this_thread::get_id();
    std::thread::id workThread;
    std::thread::id doneThread;
    int doneCalls = 0;
    JobOwner owner;
    const auto worker = makeWorker();

    worker->submit(owner, [&workThread] { workThread = std::this_thread::get_id(); },
                   [&doneThread, &doneCalls] {
                       doneThread = std::this_thread::get_id();
                       ++doneCalls;
                   });
    drain(*worker, owner);
    // Long past the job's end, its completion still waits for runCompleted.
    drain(*worker, owner);
    EXPECT_EQ(doneCalls, 0);

    worker->runCompleted();
    EXPECT_EQ(doneCalls, 1);
    EXPECT_NE(workThread, gameThread);
    EXPECT_EQ(doneThread, gameThread);

    worker->runCompleted();
    EXPECT_EQ(doneCalls, 1);
}

TEST(Worker, CompletionCanSubmitAJobWhoseCompletionRunsInALaterRunCompleted)
{
    SharedList done;
    JobOwner owner;
    const auto worker = makeWorker();

    worker->submit(owner, [] {},
                   [&worker, &owner, &done] {
                       done.append(1);
                       worker->submit(owner, [] {}, [&done] { done.append(2); });
                   });
    drain(*worker, owner);
    worker->runCompleted();
    EXPECT_EQ(done.values(), (std::vector<int>{1}));

    drain(*worker, owner);
    worker->runCompleted();
    EXPECT_EQ(done.values(), (std::vector<int>{1, 2}));
}

TEST(Worker, RegisteredRefillableIsCalledRepeatedlyWhileIdleAndNeverAfterRemoval)
{
    CountingRefillable removed;
    CountingRefillable kept;
    const auto worker = makeWorker();
    worker->addRefillable(removed);
    worker->addRefillable(kept);

    EXPECT_TRUE(waitUntil([&removed] { return removed.calls() >= 3; }));

    worker->removeRefillable(removed);
    const int callsAtRemoval = removed.calls();

    // Several more idle passes refill the one still registered, and none the removed one.
    const int keptAtRemoval = kept.calls();
    EXPECT_TRUE(waitUntil([&kept, keptAtRemoval] { return kept.calls() >= keptAtRemoval + 3; }));
    EXPECT_EQ(removed.calls(), callsAtRemoval);

    EXPECT_FALSE(removed.overlapped());
    EXPECT_FALSE(kept.overlapped());
    EXPECT_FALSE(removed.onGameThread());
    EXPECT_FALSE(kept.onGameThread());
}

TEST(Worker, RefillablesAreRefilledBetweenJobs)
{
    CountingRefillable refillable;
    std::atomic<bool> secondSubmitted{false};
    std::atomic<int> callsAfterFirst{-1};
    std::atomic<int> callsBeforeSecond{-1};
    JobOwner owner;
    const auto worker = makeWorker();
    worker->addRefillable(refillable);

    worker->submit(
        owner,
        [&] {
            waitUntil([&secondSubmitted] { return secondSubmitted.load(); });
            callsAfterFirst = refillable.calls();
        },
        [] {});
    worker->submit(owner, [&] { callsBeforeSecond = refillable.calls(); }, [] {});
    secondSubmitted = true;
    drain(*worker, owner);

    // The second job was already pending when the first ended, so no idle refill came between them.
    EXPECT_GT(callsBeforeSecond.load(), callsAfterFirst.load());
}

TEST(Worker, RemoveRefillableWaitsForItsRefillInProgressToReturn)
{
    SlowRefillable slow;
    CountingRefillable other;
    const auto worker = makeWorker();
    worker->addRefillable(slow);
    worker->addRefillable(other);
    ASSERT_TRUE(waitUntil([&slow] { return slow.entered.load(); }));

    slow.removing = true;
    worker->removeRefillable(slow);
    EXPECT_FALSE(slow.inside);

    const int otherAtRemoval = other.calls();
    EXPECT_TRUE(waitUntil([&other, otherAtRemoval] { return other.calls() >= otherAtRemoval + 3; }));
    EXPECT_EQ(slow.laterCalls, 0);
}

TEST(Worker, RemovingARefillableDuringAPassStillRefillsTheOnesAfterItInThatPass)
{
    SlowRefillable first;
    CountingRefillable second;
    FollowingRefillable third(second);
    const auto worker = makeWorker();
    worker->addRefillable(first);
    worker->addRefillable(second);
    worker->addRefillable(third);
    ASSERT_TRUE(waitUntil([&first] { return first.entered.load(); }));

    // The pass is held inside `first`'s refill while it is removed; it then goes on to `second`.
    first.removing = true;
    worker->removeRefillable(first);

    EXPECT_TRUE(waitUntil([&third] { return third.calls() >= 3; }));
    EXPECT_FALSE(third.sawBeforeSkipped());
}

TEST(Worker, DestroyingDuringALongJobReturnsOnceItEndsAndDiscardsTheJobBehindIt)
{
    std::atomic<bool> started{false};
    std::atomic<bool> release{false};
    std::atomic<bool> firstEnded{false};
    std::atomic<bool> secondRan{false};
    std::atomic<bool> secondDone{false};
    JobOwner owner;
    auto worker = makeWorker();

    worker->submit(
        owner,
        [&] {
            started = true;
            waitUntil([&release] { return release.load(); });
            firstEnded = true;
        },
        [] {});
    worker->submit(owner, [&secondRan] { secondRan = true; }, [&secondDone] { secondDone = true; });
    ASSERT_TRUE(waitUntil([&started] { return started.load(); }));

    // Ends the long job only once the destructor has had time to begin waiting for it.
    std::thread releaser([&release] {
        std::this_thread::sleep_for(50ms);
        release = true;
    });
    worker.reset();
    EXPECT_TRUE(firstEnded);
    EXPECT_FALSE(secondRan);
    EXPECT_FALSE(secondDone);

    releaser.join();
}

TEST(Worker, DiscardWaitsForTheOwnersRunningJobDropsItsPendingOneAndLeavesAnotherOwnersCompletion)
{
    std::atomic<bool> started{false};
    std::atomic<bool> release{false};
    std::atomic<bool> runningEnded{false};
    std::atomic<bool> pendingRan{false};
    SharedList done;
    JobOwner a;
    JobOwner b;
    JobOwner drains;
    const auto worker = makeWorker();

    worker->submit(b, [] {}, [&done] { done.append(1); });
    worker->submit(
        a,
        [&] {
            started = true;
            waitUntil([&release] { return release.load(); });
            runningEnded = true;
        },
        [&done] { done.append(2); });
    worker->submit(a, [&pendingRan] { pendingRan = true; }, [&done] { done.append(3); });
    // B's job ran before A's started, so B's completion is finished and waiting.
    ASSERT_TRUE(waitUntil([&started] { return started.load(); }));

    // Ends A's running job only once discard has had time to begin waiting for it.
    std::thread releaser([&release] {
        std::this_thread::sleep_for(50ms);
        release = true;
    });
    worker->discard(a);
    EXPECT_TRUE(runningEnded);
    EXPECT_TRUE(done.values().empty()); // discard ran no completion

    drain(*worker, drains);
    EXPECT_FALSE(pendingRan);
    worker->runCompleted();
    EXPECT_EQ(done.values(), (std::vector<int>{1}));

    releaser.join();
}

TEST(Worker, DiscardDropsAFinishedCompletionRunCompletedHadNotRun)
{
    bool doneRan = false;
    JobOwner a;
    JobOwner drains;
    const auto worker = makeWorker();

    worker->submit(a, [] {}, [&doneRan] { doneRan = true; });
    drain(*worker, drains); // A's job has finished, its completion waiting

    worker->discard(a);
    worker->runCompleted();
    EXPECT_FALSE(doneRan);
}

TEST(Worker, DiscardLeavesOtherOwnersJobsAndCompletionsInTheirOrder)
{
    std::atomic<bool> started{false};
    std::atomic<bool> release{false};
    SharedList ran;
    SharedList done;
    JobOwner a;
    JobOwner b;
    const auto worker = makeWorker();

    // A1, B1, A2, B2: 1, 2, 3, 4.
    worker->submit(
        a,
        [&] {
            started = true;
            waitUntil([&release] { return release.load(); });
            ran.append(1);
        },
        [&done] { done.append(1); });
    worker->submit(b, [&ran] { ran.append(2); }, [&done] { done.append(2); });
    worker->submit(a, [&ran] { ran.append(3); }, [&done] { done.append(3); });
    worker->submit(b, [&ran] { ran.append(4); }, [&done] { done.append(4); });
    ASSERT_TRUE(waitUntil([&started] { return started.load(); }));

    std::thread releaser([&release] {
        std::this_thread::sleep_for(50ms);
        release = true;
    });
    worker->discard(a);

    drain(*worker, b);
    EXPECT_EQ(ran.values(), (std::vector<int>{1, 2, 4}));
    worker->runCompleted();
    EXPECT_EQ(done.values(), (std::vector<int>{2, 4}));

    releaser.join();
}

TEST(Worker, AJobSubmittedAfterDiscardReturnsRunsAndSoDoesItsCompletion)
{
    std::atomic<bool> ran{false};
    bool doneRan = false;
    JobOwner a;
    JobOwner drains;
    const auto worker = makeWorker();
    worker->submit(a, [] {}, [] {});
    worker->discard(a);

    worker->submit(a, [&ran] { ran = true; }, [&doneRan] { doneRan = true; });
    drain(*worker, drains);
    worker->runCompleted();

    EXPECT_TRUE(ran);
    EXPECT_TRUE(doneRan);
}
