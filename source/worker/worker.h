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
        // Both must be callable.
        void submit(std::function<void()> work, std::function<void()> onDone);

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
            std::function<void()> work;
            std::function<void()> onDone;
        };

        Worker();

        void run();
        void runNextJob(std::unique_lock<std::mutex> &lock);
        void refillAll(std::unique_lock<std::mutex> &lock);

        // Guards every member below. One condition variable serves both waits, the worker's for a
        // job or the stop and removeRefillable's for a refill to end, so it is always notified with
        // notify_all.
        std::mutex mutex_;
        std::condition_variable changed_;
        std::deque<Job> pending_;
        std::vector<std::function<void()>> completed_;
        std::vector<Refillable *> refillables_; // null: removed, erased at the end of the next refill pass
        Refillable *refilling_ = nullptr; // the one whose refill() runs now, if any
        bool stopping_ = false;

        // Last, so it starts after every other member is constructed.
        std::thread thread_;
    };
} // namespace ngen::audio
