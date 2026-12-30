// Spec: audio-worker. Behaviour changes go through it.
#pragma once

#include "worker/refillable.h"

#include <ngen/error.h>

#include <chrono>
#include <condition_variable>
#include <deque>
#include <expected>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace ngen::audio
{
    // How often the idle worker refills every registered Refillable.
    inline constexpr std::chrono::milliseconds kRefillInterval{10};

    // The identity a job is submitted under, compared by address. A user of the worker holds one for
    // as long as it has jobs, or discards them before it goes.
    class JobOwner
    {
    public:
        JobOwner() = default;
        // Its address is the identity, so a copy would be a different owner.
        JobOwner(const JobOwner &) = delete;
        JobOwner &operator=(const JobOwner &) = delete;
    };

    // ngen_audio's one background thread. It runs submitted jobs one at a time in submission order,
    // hands each job's completion back to the game thread, and refills every registered Refillable
    // between jobs and every kRefillInterval while idle. Used from one game thread; the audio thread
    // never touches it.
    class Worker
    {
    public:
        // Starts the thread.
        [[nodiscard]] static std::expected<std::unique_ptr<Worker>, Error> create();

        // The thread refers to this object, so it can be neither copied nor moved.
        Worker(const Worker &) = delete;
        Worker &operator=(const Worker &) = delete;

        // Stops the thread once the job or refill in progress returns. Jobs not yet started are
        // discarded, and no completion still waiting for runCompleted ever runs.
        ~Worker();

        // `work` runs on the worker; `onDone` then runs on the game thread, in the next runCompleted.
        // Both must be callable, and `owner` must outlive the job or discard it first.
        void submit(JobOwner &owner, std::function<void()> work, std::function<void()> onDone);

        // Once this returns, no job of `owner` is running or will run, and none of its completions
        // will run. Waits for its job in progress to end; other owners' jobs and completions keep
        // their order, and none of them runs here. Only what was submitted before it is cancelled.
        // Called from the game thread, never from inside a job or a completion.
        void discard(JobOwner &owner);

        // Runs every finished job's onDone, in submission order. A job submitted by an onDone runs
        // later, and its onDone in a later call.
        void runCompleted();

        // The caller keeps `refillable` alive until it removes it, and adds it at most once.
        void addRefillable(Refillable &refillable);
        // Once this returns, the worker is not inside, and will not enter, `refillable`'s refill().
        // Waits for a refill() of it in progress to return, so it must not be called from that
        // refill().
        void removeRefillable(Refillable &refillable);

    private:
        struct Job
        {
            const JobOwner *owner = nullptr;
            std::function<void()> work;
            std::function<void()> onDone;
        };

        struct Completion
        {
            const JobOwner *owner = nullptr;
            std::function<void()> onDone;
        };

        Worker();

        void run();
        void runNextJob(std::unique_lock<std::mutex> &lock);
        void refillAll(std::unique_lock<std::mutex> &lock);

        // Guards every member below. One condition variable serves every wait, the worker's for a job
        // or the stop, removeRefillable's for a refill to end and discard's for a job to end, so it is
        // always notified with notify_all.
        std::mutex mutex_;
        std::condition_variable changed_;
        std::deque<Job> pending_;
        std::vector<Completion> completed_;
        const JobOwner *running_ = nullptr; // the owner of the job whose work runs now, if any
        std::vector<Refillable *> refillables_; // null: removed, erased at the end of the next refill pass
        Refillable *refilling_ = nullptr; // the one whose refill() runs now, if any
        bool stopping_ = false;

        // Last, so it starts after every other member is constructed.
        std::thread thread_;
    };
} // namespace ngen::audio
