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

    void Worker::submit(std::function<void()> work, std::function<void()> onDone)
    {
        {
            const std::lock_guard lock(mutex_);
            pending_.push_back(Job{std::move(work), std::move(onDone)});
        }
        changed_.notify_all();
    }

    void Worker::runCompleted()
    {
        std::vector<std::function<void()>> finished;
        {
            const std::lock_guard lock(mutex_);
            finished.swap(completed_);
        }
        // Run unlocked, so an onDone can submit.
        for (const auto &onDone : finished)
        {
            onDone();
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

        lock.unlock();
        job.work();
        lock.lock();

        completed_.push_back(std::move(job.onDone));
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
