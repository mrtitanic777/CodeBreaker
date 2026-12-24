// decompile/engine/governor.cc -- see governor.hh.
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <thread>

#include "decompile/engine/core/cpp/action.hh"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <psapi.h>
#include <io.h>
#pragma comment(lib, "psapi.lib")
#else
#include <unistd.h>
#endif

#include "decompile/engine/governor.hh"
#include "decompile/engine/small_blocks.hh"

// ---- The governor: one function may not take the machine down -------------------------------
// A wrong function start (the middle of an instruction, data that decodes) sends the analysis
// through "flow" that never ends, and its data structures grow with the square of what it saw:
// once, one run grew to 27 GB and the machine went down with it. So the program keeps its own
// account of the memory it holds (every new and delete), and a function that takes more than its
// budget (CB_MEMORY_MB, 1536 by default) or runs longer than CB_FUNCTION_SECONDS (120) is ended
// where it is: its failure is written after its marker, and the program exits. Whoever runs it
// starts it again from the next function (codebreaker/decompile/decompiler.py: _run_resuming).
// And the operating system holds it to a hard ceiling besides (a Windows job), for what the
// account does not see.
//
// With CB_THREADS=N (N > 1) N functions are analysed at once, each thread with its own analysis
// (decompiler.cc). CB_MEMORY_MB is then the whole process's: a function over its share stops
// cleanly at the analysis's next check (the one holding the most, once the process is past three
// quarters of the budget), and so does one over its time; only what the checks cannot reach
// ends the process -- with nothing written to the output, so the caller does that function
// again as it would any cut-off one.
namespace governor {
std::atomic<long long> held{0};          // bytes held now
long long budget = 0;                    // 0: not yet set up (before main) -- no limit
std::atomic<bool> tripping{false};
int threads = 1;                         // CB_THREADS
bool in_kernel = false;                  // (set_up_in_kernel: nothing here may end the process)

// What each analysing thread is doing, for the watchdog. (The analysis's own record of where it
// is -- cb_action, cb_rule, cb_steps -- is per thread: core/cpp/action.hh. The watchdog reads it
// only to say where a function was when it was stopped.)
struct Slot {
  const char* const* action = nullptr;
  const char* const* rule = nullptr;
  const unsigned long long* steps = nullptr;
  std::atomic<long long> held{0};        // what this thread's allocations hold
  std::atomic<long long> base_held{0};   // ...when its function began
  std::atomic<long long> started_ms{0};  // when its function began (0: none)
  std::atomic<long long> expired{0};     // past the time limit: the start (started_ms) of the function
                                         // to stop at its next check -- that function's, not the next one's
};
const int kMaxSlots = 64;
Slot slots[kMaxSlots];
std::atomic<bool> taken[kMaxSlots];
std::atomic<int> nslots{0};
thread_local Slot* my_slot = nullptr;

void fail_and_exit(const char* why, int code, const Slot* s) {
  if (in_kernel) return;                 // (the function stops at its next check: over_budget)
  if (tripping.exchange(true)) return;
  // (no allocation here: the stream library would come back into operator new)
  const char* act = s && s->action ? *s->action : "";
  const char* rule = s && s->rule ? *s->rule : "";
  char buf[400];
  int n;
  std::fflush(stdout);
  if (threads == 1) {
    n = std::snprintf(buf, sizeof(buf), "/* decompile failed: %s, in %s / %s */\n\n", why, act, rule);
#ifdef _WIN32
    _write(1, buf, n);
#else
    ::write(1, buf, n);
#endif
  } else {                               // (the output holds only whole functions)
    n = std::snprintf(buf, sizeof(buf), "[decompiler stopped: %s, in %s / %s]\n", why, act, rule);
#ifdef _WIN32
    _write(2, buf, n);
#else
    ::write(2, buf, n);
#endif
  }
  std::_Exit(code);
}
}  // namespace governor

namespace governor {
// (each thread counts what it takes and gives back, and tells the account every 64 KB: one count that every thread changed at every
// allocation held them all up)
thread_local long long untold = 0;
void tell() {
  const long long n = untold;
  untold = 0;
  const long long now = held.fetch_add(n, std::memory_order_relaxed) + n;
  if (my_slot) my_slot->held.fetch_add(n, std::memory_order_relaxed);
  if (n > 0 && budget && now > budget) fail_and_exit("over the memory budget (CB_MEMORY_MB)", 3, my_slot);
}
inline void count(long long n) {
  untold += n;
  if (untold > 65536 || untold < -65536) tell();
}
}  // namespace governor

void* operator new(std::size_t n) {
  if (n <= small_blocks::kLargest) {
    if (void* const p = small_blocks::take(n)) {
      governor::count((long long)small_blocks::rounded(n));
      return p;
    }
  }
  governor::count((long long)n);
  void* p = std::malloc(n + 16);
  if (!p) {
    governor::count(-(long long)n);
    throw std::bad_alloc();
  }
  *(std::size_t*)p = n;
  return (char*)p + 16;
}
void operator delete(void* p) noexcept {
  if (!p) return;
  if (small_blocks::holds(p)) {
    governor::count(-(long long)small_blocks::give(p));
    return;
  }
  char* q = (char*)p - 16;
  governor::count(-(long long)*(std::size_t*)q);
  std::free(q);
}
void operator delete(void* p, std::size_t) noexcept { operator delete(p); }
void* operator new[](std::size_t n) { return operator new(n); }
void operator delete[](void* p) noexcept { operator delete(p); }
void operator delete[](void* p, std::size_t) noexcept { operator delete(p); }

namespace governor {
long long now_ms();

long long process_bytes() {
#ifdef _WIN32
  PROCESS_MEMORY_COUNTERS_EX pm = {};
  if (GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&pm, sizeof(pm)))
    return (long long)pm.PrivateUsage;
#endif
  return held.load();
}

// Bounded analysis (docs/design/decompiler.md, "Bounded analysis"): the analysis asks, at the places it can stop
// cleanly, whether it must. A function past three quarters of the memory budget -- what the
// process held when it began, and then some -- or past CB_MAX_STEPS rule tests fails there, like
// any analysis error: its memory freed, and the next function goes on in the same process.
long long base_bytes = 0;                // what the account held when the function began (one thread)
long long soft_bytes = 0;
unsigned long long max_steps = 0;
thread_local char soft_why[200];

const char* over_budget() {
  if (max_steps && ghidra::cb_steps > max_steps) {
    std::snprintf(soft_why, sizeof(soft_why), "over the analysis budget (%llu rule tests) in %s / %s",
                  ghidra::cb_steps, ghidra::cb_action, ghidra::cb_rule);
    return soft_why;
  }
  if (threads == 1) {
    long long now = held.load();         // (not the process's: the small blocks keep what an earlier function gave back)
    if (soft_bytes && now - base_bytes > soft_bytes) {
      std::snprintf(soft_why, sizeof(soft_why), "over the analysis budget (%lld MB) in %s / %s",
                    (now - base_bytes) >> 20, ghidra::cb_action, ghidra::cb_rule);
      return soft_why;
    }
    return nullptr;
  }
  Slot* s = my_slot;
  if (s == nullptr) return nullptr;
  if (s->expired.load() != 0 && s->expired.load() == s->started_ms.load()) {
    std::snprintf(soft_why, sizeof(soft_why), "over the time limit (CB_FUNCTION_SECONDS) in %s / %s",
                  ghidra::cb_action, ghidra::cb_rule);
    return soft_why;
  }
  long long own = s->held.load() - s->base_held.load();
  bool stop = soft_bytes && own > soft_bytes;
  if (!stop && soft_bytes && held.load() > soft_bytes) {
    // the account is past three quarters of its budget: the function holding the most stops
    stop = true;
    for (int i = 0, n = nslots.load(); i < n; ++i)
      if (&slots[i] != s && slots[i].started_ms.load() && slots[i].held.load() - slots[i].base_held.load() > own)
        stop = false;
  }
  if (stop) {
    std::snprintf(soft_why, sizeof(soft_why), "over the analysis budget (%lld MB) in %s / %s",
                  own >> 20, ghidra::cb_action, ghidra::cb_rule);
    return soft_why;
  }
  return nullptr;
}

// This thread analyses functions: the watchdog is to look at it
void claim_slot() {
  if (my_slot != nullptr) return;
  int i = 0;
  while (i < kMaxSlots && taken[i].exchange(true)) ++i;
  if (i == kMaxSlots) return;
  for (int n = nslots.load(); n < i + 1 && !nslots.compare_exchange_weak(n, i + 1);) {}
  slots[i].action = &ghidra::cb_action;
  slots[i].rule = &ghidra::cb_rule;
  slots[i].steps = &ghidra::cb_steps;
  my_slot = &slots[i];
}

void release_slot() {
  Slot* s = my_slot;
  if (s == nullptr) return;
  my_slot = nullptr;
  s->started_ms = 0;
  s->expired = 0;
  s->held = 0;
  s->base_held = 0;
  taken[s - slots] = false;              // (its action, rule and steps are read only while a function runs)
}

long long held_bytes() { return held.load(); }

void begin_function() {
  ghidra::cb_steps = 0;
  if (threads == 1) base_bytes = held.load();
  if (Slot* s = my_slot) {
    s->base_held = s->held.load();
    s->started_ms = now_ms();
  }
}

void end_function() {
  if (Slot* s = my_slot) s->started_ms = 0;
}

long long now_ms() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch()).count();
}

void set_up() {
  const char* th = std::getenv("CB_THREADS");
  threads = th ? std::atoi(th) : 1;
  if (threads < 1) threads = 1;
  if (threads > kMaxSlots) threads = kMaxSlots;
  const char* mb = std::getenv("CB_MEMORY_MB");
  long long limit = (mb ? std::atoll(mb) : 1536) * 1024 * 1024;
  budget = limit;
#ifdef _WIN32
  // the operating system's ceiling: the budget and room for what is not counted (the
  // runtime's own, the stream buffers)
  HANDLE job = CreateJobObjectA(nullptr, nullptr);
  if (job) {
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION li = {};
    li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_PROCESS_MEMORY;
    li.ProcessMemoryLimit = (SIZE_T)(limit + 512LL * 1024 * 1024);
    if (SetInformationJobObject(job, JobObjectExtendedLimitInformation, &li, sizeof(li)))
      AssignProcessToJobObject(job, GetCurrentProcess());
  }
#endif
  soft_bytes = limit / 4 * 3;
  const char* st = std::getenv("CB_MAX_STEPS");
  max_steps = st ? std::strtoull(st, nullptr, 10) : 400000000ULL;
  ghidra::cb_over_budget = over_budget;
  const char* sec = std::getenv("CB_FUNCTION_SECONDS");
  const long long max_ms = (sec ? std::atoll(sec) : 120) * 1000;
  // (the count above is what was asked for; what the process really holds is more -- the
  // allocator's own overhead, memory freed but kept by the heap: one function reached the
  // operating system's ceiling with its count still under budget. So what Windows says the
  // process holds is looked at too, ten times a second.)
  // CB_TRACE=1: what the analysis is doing, five times a second, on stderr -- where a function
  // that runs long or grows spends it (the action, the rule last applied, the steps, the memory)
  const bool trace = std::getenv("CB_TRACE") != nullptr;
  std::thread([max_ms, limit, trace] {
    int tick = 0;
    for (;;) {
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
      const bool show = trace && (++tick & 1) == 0;
      for (int i = 0, n = nslots.load(); i < n; ++i) {
        Slot& sl = slots[i];
        long long s = sl.started_ms.load();
        if (!s) continue;
        if (show)
          std::fprintf(stderr, "[trace %d] %6lld ms  %-24s %-24s steps %llu  %lld MB\n", i, now_ms() - s,
                       *sl.action, *sl.rule, *sl.steps, process_bytes() >> 20);
        if (now_ms() - s > max_ms) {
          // one thread: the process ends here, as it always has. Several: the function stops at
          // its next check; one the checks do not reach (twice the limit) ends the process
          if (threads == 1) fail_and_exit("over the time limit (CB_FUNCTION_SECONDS)", 4, &sl);
          sl.expired = s;
          if (now_ms() - s > 2 * max_ms) fail_and_exit("over twice the time limit (CB_FUNCTION_SECONDS)", 4, &sl);
        }
      }
#ifdef _WIN32
      PROCESS_MEMORY_COUNTERS_EX pm = {};
      if (GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&pm, sizeof(pm)) &&
          (long long)pm.PrivateUsage > limit)
        fail_and_exit("over the memory budget (CB_MEMORY_MB)", 3, nullptr);
#endif
    }
  }).detach();
}

void set_up_in_kernel(long long memory_bytes, long long function_ms) {
  in_kernel = true;
  threads = kMaxSlots;                   // (each function answers for itself)
  budget = memory_bytes;
  soft_bytes = memory_bytes / 4 * 3;
  max_steps = 400000000ULL;
  ghidra::cb_over_budget = over_budget;
  std::thread([function_ms] {
    for (;;) {
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
      for (int i = 0, n = nslots.load(); i < n; ++i) {
        const long long s = slots[i].started_ms.load();
        if (s && now_ms() - s > function_ms) slots[i].expired = s;
      }
    }
  }).detach();                           // (the kernel keeps its DLL loaded from here on: Dc's start)
}
}  // namespace governor
