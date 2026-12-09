// Unit tests for keel::ThreadPool (KEEL-035): every task runs once, on a worker in range, and one
// worker means the calling thread, in order.
#include "keel/support.h"

#include <doctest/doctest.h>

#include <atomic>
#include <chrono>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

TEST_CASE("ThreadPool: every task runs exactly once, on a worker in range") {
    for (const unsigned workers : {1U, 2U, 3U, 8U}) {
        const keel::ThreadPool pool(workers);
        constexpr std::size_t kTasks = 1000;
        std::vector<std::atomic<int>> runs(kTasks);
        std::atomic<bool> worker_in_range{true};
        pool.run(kTasks, [&](unsigned worker, std::size_t i) {
            runs[i].fetch_add(1);
            if (worker >= pool.size()) {
                worker_in_range = false;
            }
        });
        bool once = true;
        for (const auto& r : runs) {
            once = once && r.load() == 1;
        }
        CHECK(once);
        CHECK(worker_in_range.load());
    }
}

TEST_CASE("ThreadPool: one worker runs everything on the calling thread, in order") {
    const keel::ThreadPool pool(1);
    std::vector<std::size_t> seen;
    const std::thread::id caller = std::this_thread::get_id();
    bool same = true;
    pool.run(5, [&](unsigned worker, std::size_t i) {
        same = same && worker == 0 && std::this_thread::get_id() == caller;
        seen.push_back(i);
    });
    CHECK(same);
    CHECK(seen == std::vector<std::size_t>{0, 1, 2, 3, 4});
}

TEST_CASE("ThreadPool: a worker runs one task at a time, so per-worker state needs no lock") {
    const keel::ThreadPool pool(4);
    std::vector<std::atomic<int>> busy(pool.size());
    std::atomic<bool> overlap{false};
    pool.run(400, [&](unsigned worker, std::size_t) {
        if (busy[worker].fetch_add(1) != 0) {
            overlap = true;
        }
        std::this_thread::yield();
        busy[worker].fetch_sub(1);
    });
    CHECK(!overlap.load());
}

TEST_CASE("ThreadPool: zero workers means one, and hardware() is at least 1") {
    CHECK(keel::ThreadPool(0).size() == 1);
    CHECK(keel::ThreadPool::hardware() >= 1);
    std::size_t count = 0;
    keel::ThreadPool(4).run(0, [&](unsigned, std::size_t) { ++count; });
    CHECK(count == 0);
}

TEST_CASE("ThreadPool: the calling thread is worker 0, and works") {
    const keel::ThreadPool pool(2);
    const std::thread::id caller = std::this_thread::get_id();
    std::mutex m;
    std::set<unsigned> workers;
    bool zero_is_caller = true;
    pool.run(50, [&](unsigned worker, std::size_t) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        const std::lock_guard<std::mutex> lock(m);
        workers.insert(worker);
        if (worker == 0) {
            zero_is_caller = zero_is_caller && std::this_thread::get_id() == caller;
        }
    });
    CHECK(workers == std::set<unsigned>{0, 1}); // 50 ms of work: both take some
    CHECK(zero_is_caller);
}
