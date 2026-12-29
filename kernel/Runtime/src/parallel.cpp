#include "core/parallel.hpp"


#include <algorithm>

#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/sys.hpp"
#include "core/text.hpp"

namespace cb::parallel {

int cpu_count() {
    const unsigned n = std::thread::hardware_concurrency();
    return n == 0 ? 4 : static_cast<int>(n);
}

int fitting_workers(int processors, double total_gb) {
    int n = processors - 2;   // (two left for the machine's owner and the process handing out work)
    if (total_gb >= 0) n = std::min(n, static_cast<int>(total_gb * 3 / 4 / 0.5));
    return std::max(1, n);
}

int fitting_engines(int processors, double total_gb) {
    int n = processors > 4 ? processors - 2 : processors;
    if (total_gb >= 0) n = std::min(n, static_cast<int>(total_gb * 3 / 4 / 0.125));
    return std::max(1, n);
}

WorkerPolicy for_engines(WorkerPolicy policy) {
    if (policy.workers <= 0) policy.workers = fitting_engines(cpu_count(), sys::total_memory_gb().value_or(-1));
    return policy;
}

bool is_little_memory(double total_gb) { return total_gb >= 0 && total_gb < kLittleMemoryGb; }

bool little_memory() {
    static const bool computer = is_little_memory(sys::total_memory_gb().value_or(-1));
    return env::flag("CB_LITTLE_MEMORY", computer);
}

int workers(const WorkerPolicy& policy) {
    int n = policy.workers;
    if (auto v = env::get("CB_JOBS")) {
        if (auto parsed = text::parse_int<int>(text::trim(*v))) n = *parsed;
    }
    if (n <= 0) {
        static const int fitting = fitting_workers(cpu_count(), sys::total_memory_gb().value_or(-1));
        n = fitting;
    }
    const bool low = env::flag("CB_LOW_LOAD", policy.low_load);
    return low ? std::min(n, kLowLoad) : n;
}

double available_gb() { return sys::available_memory_gb(); }

bool throttle(int cores, bool below_normal) {
    bool ok = true;
    if (below_normal) ok = sys::lower_priority() && ok;
    if (cores > 0) ok = sys::limit_cores(cores) && ok;
    return ok;
}

ThreadPool::ThreadPool(std::size_t threads) : ThreadPool(threads, {}) {}

ThreadPool::ThreadPool(std::size_t threads, std::function<void()> on_start) : on_start_(std::move(on_start)) {
    if (threads == 0) threads = static_cast<std::size_t>(workers());
    threads_.reserve(threads);
    for (std::size_t i = 0; i < threads; ++i) threads_.emplace_back([this] { run(); });
}

ThreadPool::~ThreadPool() {
    {
        std::lock_guard lock(mutex_);
        stopping_ = true;
    }
    wake_.notify_all();
    for (auto& t : threads_) t.join();
}

void ThreadPool::enqueue(std::function<void()> task) {
    {
        std::lock_guard lock(mutex_);
        queue_.push_back(std::move(task));
    }
    wake_.notify_one();
}

void ThreadPool::run() {
    if (on_start_) on_start_();
    while (true) {
        std::function<void()> task;
        {
            std::unique_lock lock(mutex_);
            wake_.wait(lock, [this] { return stopping_ || !queue_.empty(); });
            if (queue_.empty()) return;   // stopping, and nothing left to do
            task = std::move(queue_.front());
            queue_.pop_front();
        }
        try {
            task();
        } catch (...) {
            // A task's own failure is carried by its future (submit) or is, for enqueue, deliberately dropped.
        }
    }
}

}  // namespace cb::parallel
