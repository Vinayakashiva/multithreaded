#include "thread_pool.hpp"

#include <atomic>
#include <cstdlib>
#include <future>
#include <iostream>
#include <numeric>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

void expect_true(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
        ++g_failures;
    }
}

template <typename A, typename B>
void expect_eq(const A& actual, const B& expected, const std::string& msg) {
    if (!(actual == static_cast<A>(expected))) {
        std::cerr << "[FAIL] " << msg << " (actual=" << actual
                  << ", expected=" << expected << ")\n";
        ++g_failures;
    }
}

void test_zero_threads_throws() {
    bool threw = false;
    try {
        mfa::ThreadPool pool(0);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect_true(threw, "ThreadPool(0) throws std::invalid_argument");
}

void test_parallel_execution_and_wait_idle() {
    mfa::ThreadPool pool(4);
    expect_eq(pool.thread_count(), 4ULL, "thread_count == 4");

    constexpr std::size_t kTasks = 1000;
    std::vector<int> slots(kTasks, 0);
    std::atomic<int> sum{0};

    for (std::size_t i = 0; i < kTasks; ++i) {
        pool.enqueue([&, i]() {
            slots[i] = static_cast<int>(i + 1);
            sum.fetch_add(slots[i], std::memory_order_relaxed);
        });
    }

    pool.wait_idle();
    expect_eq(pool.completed_tasks(), kTasks, "completed_tasks == 1000");
    expect_eq(sum.load(), 500500, "parallel sum == 500500");

    const int expected_vec_sum = std::accumulate(slots.begin(), slots.end(), 0);
    expect_eq(expected_vec_sum, 500500, "disjoint slots sum == 500500");
}

void test_submit_futures_and_exceptions() {
    mfa::ThreadPool pool(3);

    std::vector<std::future<int>> futs;
    for (int i = 0; i < 20; ++i) {
        futs.push_back(pool.submit([i]() { return i * i; }));
    }

    for (int i = 0; i < 20; ++i) {
        expect_eq(futs[static_cast<std::size_t>(i)].get(), i * i, "future result matches");
    }

    auto err_fut = pool.submit([]() -> int {
        throw std::runtime_error("future boom");
    });
    bool future_threw = false;
    try {
        (void)err_fut.get();
    } catch (const std::runtime_error&) {
        future_threw = true;
    }
    expect_true(future_threw, "submit() propagates task exception via future");

    pool.enqueue([]() {
        throw std::runtime_error("enqueue boom");
    });
    bool idle_threw = false;
    try {
        pool.wait_idle();
    } catch (const std::runtime_error&) {
        idle_threw = true;
    }
    expect_true(idle_threw, "wait_idle() rethrows exception from enqueue()");

    // Pool remains usable after exception handling.
    std::atomic<bool> ran{false};
    pool.enqueue([&]() { ran.store(true); });
    pool.wait_idle();
    expect_true(ran.load(), "pool continues working after task exception");
}

void test_shutdown_rejects_new_tasks() {
    mfa::ThreadPool pool(2);
    pool.shutdown();
    pool.shutdown();  // idempotent

    bool threw = false;
    try {
        pool.enqueue([]() {});
    } catch (const std::runtime_error&) {
        threw = true;
    }
    expect_true(threw, "enqueue after shutdown throws std::runtime_error");
}

}  // namespace

int main() {
    test_zero_threads_throws();
    test_parallel_execution_and_wait_idle();
    test_submit_futures_and_exceptions();
    test_shutdown_rejects_new_tasks();

    if (g_failures > 0) {
        std::cerr << g_failures << " test(s) failed in test_thread_pool.\n";
        return EXIT_FAILURE;
    }
    std::cout << "All test_thread_pool tests passed.\n";
    return EXIT_SUCCESS;
}
