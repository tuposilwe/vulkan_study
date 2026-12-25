// WorkerPool keeps a few threads waiting for work. run() hands each one a
// job, and the last thread to finish wakes run() up again.
#include "core/WorkerPool.hpp"

#include <stdexcept>

WorkerPool::WorkerPool(uint32_t threadCount)
{
    // The caller is thread 0, so the pool starts one fewer of its own.
    uint32_t ownThreads = threadCount > 1 ? threadCount - 1 : 0;
    threads_.reserve(ownThreads);
    for (uint32_t i = 0; i < ownThreads; ++i)
        threads_.emplace_back([this, i](std::stop_token stop) { threadMain(stop, i + 1); });
}

WorkerPool::~WorkerPool()
{
    // request_stop wakes every thread waiting on batchStarted_, because the
    // wait below is given the stop token. Then jthread's destructor joins.
    for (std::jthread &thread : threads_)
        thread.request_stop();
    threads_.clear();
}

void WorkerPool::run(const std::vector<std::function<void()>> &jobs)
{
    if (jobs.empty())
        return;
    if (jobs.size() > threadCount())
        throw std::logic_error("WorkerPool::run: more jobs than threads");

    // Hand jobs 1 and up to the pool's threads; only wake them if there are
    // any.
    std::unique_lock lock(mutex_);
    jobs_ = &jobs;
    jobCount_ = static_cast<uint32_t>(jobs.size());
    running_ = jobCount_ - 1;
    error_ = nullptr;
    if (running_ > 0)
    {
        ++batch_;
        batchStarted_.notify_all();
    }
    lock.unlock();

    // Job 0 runs here, while the others run on their threads.
    try
    {
        jobs[0]();
    }
    catch (...)
    {
        std::lock_guard errorLock(mutex_);
        if (!error_)
            error_ = std::current_exception();
    }

    lock.lock();
    batchFinished_.wait(lock, [this] { return running_ == 0; });
    jobs_ = nullptr;
    jobCount_ = 0;
    if (error_)
        std::rethrow_exception(error_);
}

void WorkerPool::threadMain(std::stop_token stop, uint32_t index)
{
    uint64_t lastBatch = 0;
    while (true)
    {
        const std::function<void()> *job = nullptr;
        {
            std::unique_lock lock(mutex_);
            // Sleep until a new batch starts or the pool is stopping.
            if (!batchStarted_.wait(lock, stop, [&] { return batch_ != lastBatch; }))
                return; // stop requested
            lastBatch = batch_;
            // Batches smaller than the pool leave the last threads idle. A
            // thread with a job always runs before run() returns, since
            // run() waits for it.
            if (index >= jobCount_)
                continue;
            job = &(*jobs_)[index];
        }

        // The job runs without the lock, so all jobs run at the same time.
        std::exception_ptr error;
        try
        {
            (*job)();
        }
        catch (...)
        {
            error = std::current_exception();
        }

        std::lock_guard lock(mutex_);
        if (error && !error_)
            error_ = error;
        if (--running_ == 0)
            batchFinished_.notify_one();
    }
}
