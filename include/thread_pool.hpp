#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <exception>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <queue>
#include <stdexcept>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace mfa {

/**
 * @brief Fixed-size worker thread pool backed by a mutex-protected FIFO work queue.
 *
 * Uses std::condition_variable for worker wakeup and idle completion barriers.
 * Exceptions thrown by tasks submitted via submit() are propagated through their
 * std::future; exceptions thrown by tasks submitted via enqueue() are captured
 * safely and rethrown by wait_idle() without terminating worker threads.
 */
class ThreadPool {
public:
    /**
     * @brief Construct a thread pool with num_threads worker threads.
     * @throws std::invalid_argument if num_threads == 0.
     */
    explicit ThreadPool(std::size_t num_threads);

    ThreadPool(const ThreadPool&) = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;
    ThreadPool(ThreadPool&&) = delete;
    ThreadPool& operator=(ThreadPool&&) = delete;

    /**
     * @brief Gracefully shut down the pool, waiting for queued tasks to finish.
     */
    ~ThreadPool();

    /**
     * @brief Enqueue a void task onto the shared work queue.
     * @throws std::runtime_error if the pool has already been shut down.
     */
    void enqueue(std::function<void()> task);

    /**
     * @brief Submit a callable returning R and obtain a std::future<R>.
     * @throws std::runtime_error if the pool has already been shut down.
     */
    template <typename Func, typename... Args>
    auto submit(Func&& func, Args&&... args)
        -> std::future<std::invoke_result_t<Func, Args...>> {
        using ReturnType = std::invoke_result_t<Func, Args...>;

        auto packaged = std::make_shared<std::packaged_task<ReturnType()>>(
            std::bind(std::forward<Func>(func), std::forward<Args>(args)...));
        std::future<ReturnType> fut = packaged->get_future();

        enqueue([packaged]() { (*packaged)(); });
        return fut;
    }

    /**
     * @brief Block until all currently queued and running tasks complete.
     *        Rethrows the first captured exception from enqueue()'d tasks, if any.
     */
    void wait_idle();

    /**
     * @brief Stop accepting new tasks, drain pending tasks, and join all worker threads.
     *        Safe to call multiple times.
     */
    void shutdown() noexcept;

    /**
     * @brief Number of worker threads owned by this pool.
     */
    std::size_t thread_count() const noexcept;

    /**
     * @brief Total number of tasks completed since pool creation.
     */
    std::size_t completed_tasks() const noexcept;

private:
    void worker_loop();

    std::vector<std::thread> workers_;
    std::queue<std::function<void()>> tasks_;

    mutable std::mutex queue_mutex_;
    std::condition_variable work_cv_;
    std::condition_variable idle_cv_;

    std::size_t active_workers_ = 0;
    bool stopping_ = false;
    std::exception_ptr first_exception_;
    std::atomic<std::size_t> completed_tasks_{0};
};

}  // namespace mfa
