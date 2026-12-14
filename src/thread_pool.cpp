#include "thread_pool.hpp"

namespace mfa {

ThreadPool::ThreadPool(std::size_t num_threads) {
    if (num_threads == 0) {
        throw std::invalid_argument("ThreadPool requires at least 1 worker thread.");
    }

    workers_.reserve(num_threads);
    try {
        for (std::size_t i = 0; i < num_threads; ++i) {
            workers_.emplace_back(&ThreadPool::worker_loop, this);
        }
    } catch (...) {
        shutdown();
        throw;
    }
}

ThreadPool::~ThreadPool() {
    shutdown();
}

void ThreadPool::enqueue(std::function<void()> task) {
    if (!task) {
        throw std::invalid_argument("Cannot enqueue an empty task.");
    }

    {
        std::lock_guard<std::mutex> lock(queue_mutex_);
        if (stopping_) {
            throw std::runtime_error("Cannot enqueue task into a stopped ThreadPool.");
        }
        tasks_.push(std::move(task));
    }
    work_cv_.notify_one();
}

void ThreadPool::wait_idle() {
    std::exception_ptr captured;
    {
        std::unique_lock<std::mutex> lock(queue_mutex_);
        idle_cv_.wait(lock, [this]() {
            return tasks_.empty() && active_workers_ == 0;
        });
        captured = first_exception_;
        first_exception_ = nullptr;
    }
    if (captured) {
        std::rethrow_exception(captured);
    }
}

void ThreadPool::shutdown() noexcept {
    {
        std::lock_guard<std::mutex> lock(queue_mutex_);
        if (stopping_) {
            // Even if already stopping, ensure threads are joined below.
        } else {
            stopping_ = true;
        }
    }
    work_cv_.notify_all();

    for (std::thread& worker : workers_) {
        if (worker.joinable()) {
            worker.join();
        }
    }
}

std::size_t ThreadPool::thread_count() const noexcept {
    return workers_.size();
}

std::size_t ThreadPool::completed_tasks() const noexcept {
    return completed_tasks_.load(std::memory_order_relaxed);
}

void ThreadPool::worker_loop() {
    while (true) {
        std::function<void()> task;
        {
            std::unique_lock<std::mutex> lock(queue_mutex_);
            work_cv_.wait(lock, [this]() {
                return stopping_ || !tasks_.empty();
            });

            if (stopping_ && tasks_.empty()) {
                return;
            }

            task = std::move(tasks_.front());
            tasks_.pop();
            ++active_workers_;
        }

        std::exception_ptr task_exception;
        try {
            task();
        } catch (...) {
            task_exception = std::current_exception();
        }

        completed_tasks_.fetch_add(1, std::memory_order_relaxed);

        bool now_idle = false;
        {
            std::lock_guard<std::mutex> lock(queue_mutex_);
            if (task_exception && !first_exception_) {
                first_exception_ = task_exception;
            }
            --active_workers_;
            now_idle = tasks_.empty() && active_workers_ == 0;
        }
        if (now_idle) {
            idle_cv_.notify_all();
        }
    }
}

}  // namespace mfa
