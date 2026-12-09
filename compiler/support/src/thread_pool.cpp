// keel::ThreadPool (support.h, KEEL-035).
#include "keel/support.h"

#include <algorithm>
#include <atomic>
#include <thread>
#include <vector>

namespace keel {

void ThreadPool::run(std::size_t tasks,
                     const std::function<void(unsigned worker, std::size_t task)>& task) const {
    if (workers_ == 1 || tasks <= 1) {
        for (std::size_t i = 0; i < tasks; ++i) {
            task(0, i);
        }
        return;
    }
    std::atomic<std::size_t> next{0};
    const auto work = [&](unsigned worker) {
        for (std::size_t i = next.fetch_add(1); i < tasks; i = next.fetch_add(1)) {
            task(worker, i);
        }
    };
    const auto n = static_cast<unsigned>(std::min<std::size_t>(workers_, tasks));
    std::vector<std::thread> threads;
    threads.reserve(n - 1);
    for (unsigned w = 1; w < n; ++w) {
        threads.emplace_back(work, w);
    }
    work(0); // the calling thread is worker 0
    for (std::thread& t : threads) {
        t.join();
    }
}

unsigned ThreadPool::hardware() noexcept {
    return std::max(1U, std::thread::hardware_concurrency());
}

} // namespace keel
