#pragma once

#include <condition_variable>
#include <cstdint>
#include <exception>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

// A fixed set of threads that run a batch of jobs side by side and report
// back when all of them are done. The threads start once and live as long
// as the pool, so a batch costs only a wake-up, not a thread start: this
// matters when a batch runs every frame.
//
// The thread that calls run() takes part: it runs the first job itself
// instead of sleeping until the others finish. So a pool of threadCount
// threads starts only threadCount - 1 of its own, and a batch of one job
// wakes no thread at all.
//
// The renderer uses it to record command buffers on several threads. The
// pool itself knows nothing about Vulkan.
class WorkerPool
{
public:
    // threadCount counts the calling thread too, so it is at least 1.
    explicit WorkerPool(uint32_t threadCount);
    // Stops the threads and waits for them. A batch never outlives run(), so
    // there is nothing left to finish.
    ~WorkerPool();

    WorkerPool(const WorkerPool &) = delete;
    WorkerPool &operator=(const WorkerPool &) = delete;

    uint32_t threadCount() const { return static_cast<uint32_t>(threads_.size()) + 1; }

    // Runs the jobs at the same time, each on its own thread, and returns
    // once every job has finished. jobs[0] runs on the calling thread, and
    // jobs[i] on the pool's thread i - 1, so job i always runs on the same
    // thread. At most threadCount() jobs. If a job throws, run() throws one
    // of the exceptions after all jobs are done.
    void run(const std::vector<std::function<void()>> &jobs);

private:
    void threadMain(std::stop_token stop, uint32_t index);

    std::mutex mutex_;
    // Wakes the threads when a batch starts, and run() when one finishes.
    std::condition_variable_any batchStarted_;
    std::condition_variable batchFinished_;
    // The current batch. Each new batch gets the next number, so a thread can
    // tell a new batch from one it already ran.
    // jobCount_ is kept apart from jobs_ because a thread without a job may
    // wake up only after run() returned; it then finds a count of zero and
    // never touches the job list.
    const std::vector<std::function<void()>> *jobs_ = nullptr;
    uint32_t jobCount_ = 0;
    uint64_t batch_ = 0;
    uint32_t running_ = 0;
    std::exception_ptr error_;
    // The pool's own threads, all but the caller. Last, so the threads stop
    // (jthread joins in its destructor) before the members they use are
    // destroyed.
    std::vector<std::jthread> threads_;
};
