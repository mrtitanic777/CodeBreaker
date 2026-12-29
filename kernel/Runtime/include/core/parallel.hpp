// core/parallel.hpp -- threads are the default way CodeBreaker runs things side by side.
//
// THE LAYERING: this header is the PRIMITIVE -- the worker count, the ThreadPool, parallel_for / parallel_map. Use it
// for plain data-parallel loops where every item runs and the first exception ends the call. jobs/pool.hpp is the
// POLICY layer on top of it (keys, retry-alone of a crashing share, `crashed` results, results as each item finishes,
// the knowledge recording carried to the workers, and `isolated()` subprocesses with timeouts): reach for it when an
// item can fail on its own and the batch must go on, or the work waits on another program. Its thread loop
// (jobs::detail::run_tasks) is a ThreadPool of this header. A new raw std::thread pool is the third way: do not.
// A single dedicated thread (a timeout runner, a process-output reader, a server) is not a pool and stays a thread.
//
// ThreadPool runs submitted tasks on a fixed set of threads; parallel_for / parallel_map spread a range over a
// pool (the calling thread helps, so calling them from inside a pool task cannot deadlock). The first
// exception a task throws is rethrown to the caller once the range has finished. workers() is the one number
// that says how many things run at once: CB_JOBS, or the `workers` setting, otherwise every processor but two that the memory carries,
// and never more than kLowLoad when low_load is on. Each Unicorn engine or DOS executive belongs to ONE
// thread; instances share nothing mutable except through a ShardedCache.
// See docs/development/cpp-guide.md, section 11.
#pragma once

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <exception>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace cb::parallel {

// What the settings contribute to the worker count (from cb::Config once that exists); the environment
// overrides both.
struct WorkerPolicy {
    int workers = 0;          // settings "workers"; 0 = automatic
    bool low_load = false;    // settings "low_load"
};

inline constexpr int kLowLoad = 4;   // what low_load holds everything to

// How many things run side by side: CB_JOBS, else policy.workers, else what the computer carries (fitting_workers); under
// low_load (CB_LOW_LOAD or the policy) at most kLowLoad.
int workers(const WorkerPolicy& policy = {});
int cpu_count();
// How many things a computer with `processors` and `total_gb` of memory (negative: not known) runs side by side when nobody says: every
// processor but two, and no more than three quarters of the memory carry at half a gigabyte each -- at least 1.
int fitting_workers(int processors, double total_gb);
// The same for the decompiler's engine, whose processes are small on a small computer: every processor of a computer with four or fewer (two
// left free on a larger one), as far as three quarters of the memory carry at an eighth of a gigabyte each. for_engines gives a policy that
// says so where nobody said a number.
int fitting_engines(int processors, double total_gb);
WorkerPolicy for_engines(WorkerPolicy policy);

// Whether to do without what is held only to be faster (tables, programs kept open): CB_LITTLE_MEMORY, else a computer with less than
// kLittleMemoryGb of memory. The output is the same either way.
inline constexpr double kLittleMemoryGb = 1.0;
bool little_memory();
bool is_little_memory(double total_gb);   // (negative: not known, which is not little)

// Memory the system can still give out without paging, in GB (RAM free and commit left, whichever is less);
// negative if unknown.
double available_gb();

// Lower this process's priority and/or pin it to the first `cores` processors (children inherit both).
bool throttle(int cores = 0, bool below_normal = true);

class ThreadPool {
public:
    // `threads` workers; 0 means workers().
    explicit ThreadPool(std::size_t threads = 0);
    // `on_start` runs first on each of the threads, on that thread (it must not throw).
    ThreadPool(std::size_t threads, std::function<void()> on_start);
    ThreadPool(const ThreadPool&) = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;
    ~ThreadPool();   // finishes queued tasks, then joins

    std::size_t size() const { return threads_.size(); }

    // Queue a task; the future carries its result or its exception.
    template <class F>
    auto submit(F&& fn) -> std::future<std::invoke_result_t<std::decay_t<F>>> {
        using R = std::invoke_result_t<std::decay_t<F>>;
        auto task = std::make_shared<std::packaged_task<R()>>(std::forward<F>(fn));
        std::future<R> fut = task->get_future();
        enqueue([task] { (*task)(); });
        return fut;
    }

    // Queue a fire-and-forget task (exceptions are swallowed: use submit when the outcome matters).
    void enqueue(std::function<void()> task);

private:
    void run();
    std::function<void()> on_start_;
    std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<std::function<void()>> queue_;
    bool stopping_ = false;
    std::vector<std::thread> threads_;
};

// Call fn(i) for every i in [0, count), spread over the pool; returns when all have run. The first exception
// is rethrown (the rest of the range still runs).
template <class F>
void parallel_for(ThreadPool& pool, std::size_t count, F&& fn) {
    if (count == 0) return;
    struct State {
        std::decay_t<F> fn;
        std::atomic<std::size_t> next{0};
        std::atomic<std::size_t> done{0};
        std::size_t count;
        std::mutex mutex;
        std::condition_variable finished;
        std::exception_ptr first_error;
        State(F&& f, std::size_t n) : fn(std::forward<F>(f)), count(n) {}
    };
    auto state = std::make_shared<State>(std::forward<F>(fn), count);
    auto work = [state] {
        while (true) {
            const std::size_t i = state->next.fetch_add(1);
            if (i >= state->count) return;
            try {
                state->fn(i);
            } catch (...) {
                std::lock_guard lock(state->mutex);
                if (!state->first_error) state->first_error = std::current_exception();
            }
            if (state->done.fetch_add(1) + 1 == state->count) {
                std::lock_guard lock(state->mutex);
                state->finished.notify_all();
            }
        }
    };
    const std::size_t helpers = std::min(pool.size(), count) - (count > 0 ? 1 : 0);
    for (std::size_t h = 0; h < helpers; ++h) pool.enqueue(work);
    work();   // the caller works too
    std::unique_lock lock(state->mutex);
    state->finished.wait(lock, [&] { return state->done.load() == state->count; });
    if (state->first_error) std::rethrow_exception(state->first_error);
}

// The same on a pool made for the call, sized by workers().
template <class F>
void parallel_for(std::size_t count, F&& fn) {
    ThreadPool pool(static_cast<std::size_t>(std::min<std::size_t>(count, static_cast<std::size_t>(workers()))));
    parallel_for(pool, count, std::forward<F>(fn));
}

// fn applied to every element, results in input order.
template <class In, class F>
auto parallel_map(ThreadPool& pool, const std::vector<In>& input, F&& fn) {
    using R = std::invoke_result_t<F&, const In&>;
    std::vector<std::optional<R>> slots(input.size());
    parallel_for(pool, input.size(), [&](std::size_t i) { slots[i].emplace(fn(input[i])); });
    std::vector<R> out;
    out.reserve(slots.size());
    for (auto& s : slots) out.push_back(std::move(*s));
    return out;
}

// A map shared between threads: sharded by key hash so that threads rarely contend, keyed by content hash by
// convention (a decoded-instruction cache, a compiled-pattern cache). Values are returned by copy.
template <class Key, class Value, class Hash = std::hash<Key>, std::size_t Shards = 16>
class ShardedCache {
public:
    // The cached value, computing it (outside the shard's lock) if absent. Two threads racing on the same new
    // key may both compute; the first insertion wins and both get that value.
    template <class Compute>
    Value get_or_compute(const Key& key, Compute&& compute) {
        Shard& s = shard(key);
        {
            std::lock_guard lock(s.mutex);
            if (auto it = s.map.find(key); it != s.map.end()) return it->second;
        }
        Value fresh = compute();
        std::unique_lock lock(s.mutex);
        return s.map.try_emplace(key, std::move(fresh)).first->second;
    }
    std::optional<Value> find(const Key& key) const {
        const Shard& s = shard(key);
        std::lock_guard lock(s.mutex);
        auto it = s.map.find(key);
        if (it == s.map.end()) return std::nullopt;
        return it->second;
    }
    std::size_t size() const {
        std::size_t n = 0;
        for (const Shard& s : shards_) {
            std::lock_guard lock(s.mutex);
            n += s.map.size();
        }
        return n;
    }
    void clear() {
        for (Shard& s : shards_) {
            std::unique_lock lock(s.mutex);
            s.map.clear();
        }
    }

private:
    struct Shard {
        // (a plain mutex: std::shared_mutex of MinGW-w64's libstdc++ (winpthreads' read-write lock) lets a writer in beside
        // readers, and two threads then insert into one shard's map at once: a cache of ten keys held eleven)
        mutable std::mutex mutex;
        std::unordered_map<Key, Value, Hash> map;
    };
    Shard& shard(const Key& k) { return shards_[Hash{}(k) % Shards]; }
    const Shard& shard(const Key& k) const { return shards_[Hash{}(k) % Shards]; }
    std::array<Shard, Shards> shards_;
};

}  // namespace cb::parallel
