// Spec: audio-worker. Behaviour changes go through it.
#include "worker/worker.h"

#include <algorithm>
#include <utility>

namespace ngen::audio
{
    std::expected<std::unique_ptr<Worker>, Error> Worker::create()
    {
        // Starting a thread fails only by throwing std::system_error, which ngen doesn't catch, so
        // this always returns a worker.
        return std::unique_ptr<Worker>(new Worker());
    }

    Worker::Worker() : thread_([this] { run(); })
    {
    }

    Worker::~Worker()
    {
        {
            const std::lock_guard lock(mutex_);
            stopping_ = true;
        }
        changed_.notify_all();
        thread_.join();
    }

    void Worker::submit(JobOwner &owner, std::function<void()> work, std::function<void()> onDone)
    {
        {
            const std::lock_guard lock(mutex_);
            pending_.push_back(Job{.owner = &owner, .work = std::move(work), .onDone = std::move(onDone)});
        }
        changed_.notify_all();
    }

    void Worker::discard(JobOwner &owner)
    {
        std::unique_lock lock(mutex_);
        // Pending jobs go first, so the worker can't start another of the owner's while this waits.
        std::erase_if(pending_, [&owner](const Job &job) { return job.owner == &owner; });
        changed_.wait(lock, [this, &owner] { return running_ != &owner; });
        // The job just waited for queued its completion under the lock that ended it, so it is here.
        std::erase_if(completed_, [&owner](const Completion &completion) { return completion.owner == &owner; });
    }

    void Worker::runCompleted()
    {
        std::vector<Completion> finished;
        {
            const std::lock_guard lock(mutex_);
            finished.swap(completed_);
        }
        // Run unlocked, so an onDone can submit.
        for (const Completion &completion : finished)
        {
            completion.onDone();
        }
    }

    void Worker::addRefillable(Refillable &refillable)
    {
        const std::lock_guard lock(mutex_);
        refillables_.push_back(&refillable);
    }

    void Worker::removeRefillable(Refillable &refillable)
    {
        std::unique_lock lock(mutex_);
        // Nulled rather than erased, so a refill pass in progress keeps its place; refillAll erases it.
        std::ranges::replace(refillables_, &refillable, nullptr);
        changed_.wait(lock, [&] { return refilling_ != &refillable; });
    }

    void Worker::run()
    {
        std::unique_lock lock(mutex_);
        while (!stopping_)
        {
            if (!pending_.empty())
            {
                runNextJob(lock);
            }
            else if (changed_.wait_for(lock, kRefillInterval, [this] { return stopping_ || !pending_.empty(); }))
            {
                // Woken for a job or the stop, before the interval passed: no refill yet.
                continue;
            }
            refillAll(lock);
        }
    }

    // Called and returns with `lock` held; the job itself runs unlocked.
    void Worker::runNextJob(std::unique_lock<std::mutex> &lock)
    {
        Job job = std::move(pending_.front());
        pending_.pop_front();
        running_ = job.owner;

        lock.unlock();
        job.work();
        lock.lock();

        // Under one lock, so discard sees the job either running or with its completion queued.
        completed_.push_back(Completion{.owner = job.owner, .onDone = std::move(job.onDone)});
        running_ = nullptr;
        changed_.notify_all();
    }

    // Called and returns with `lock` held; each refill() runs unlocked, so a slow refill blocks
    // neither submit nor runCompleted. Entries removed meanwhile are null until the pass ends, so no
    // removal shifts the entries the pass has yet to reach.
    void Worker::refillAll(std::unique_lock<std::mutex> &lock)
    {
        for (size_t i = 0; i < refillables_.size() && !stopping_; ++i)
        {
            Refillable *const refillable = refillables_[i];
            if (refillable == nullptr)
            {
                continue;
            }
            refilling_ = refillable;

            lock.unlock();
            refillable->refill();
            lock.lock();

            refilling_ = nullptr;
            changed_.notify_all();
        }
        std::erase(refillables_, nullptr);
    }
} // namespace ngen::audio
