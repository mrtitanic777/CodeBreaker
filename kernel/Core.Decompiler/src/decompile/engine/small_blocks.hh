// decompile/engine/small_blocks.hh -- the memory of the decompiler program's small objects (governor.cc's operator new).
//
// An analysis makes and drops millions of small objects (varnodes, operations, the nodes of sets and lists), and a third of its
// time was the general heap finding room for them. Here a block of up to 1024 bytes comes from its thread's own list of blocks of
// its size: taking one and giving one back is a few instructions, with no lock and nothing written beside the block. A page of
// 64 KB holds blocks of one size, and all pages lie in one reserved range of addresses, so a block's place says its size.
// The memory a page takes is kept until the program ends: it serves the next function. A block given back on another thread than
// it was taken on goes to that thread's list. What a thread has left when it ends serves the threads after it (Rest). When the
// range is used up, the general heap serves the rest.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#if defined(_M_X64) || defined(__x86_64__)
#include <xmmintrin.h>
#endif

#include "core/process_memory.hpp"

namespace small_blocks {

constexpr std::size_t kLargest = 1024, kStep = 16, kClasses = kLargest / kStep + 1;
constexpr std::size_t kPage = std::size_t{1} << 16, kSpan = 16 * kPage;       // (a thread takes 1 MB of pages at a time)
// 64 GB of addresses, taken from the system as used; a 32-bit program has 2 to 4 in all, and gives a quarter of one to these
constexpr std::size_t kRange = std::size_t{1} << (sizeof(void*) == 8 ? 36 : 28);

inline char* range = nullptr;                      // null: no such range could be had (or it is not yet asked for)
inline std::atomic<std::size_t> range_used{0};
inline std::atomic<int> range_state{0};            // 0 not asked for, 1 being asked for, 2 there, 3 none
inline std::uint8_t class_of[kRange / kPage];      // a page's block size, in steps

struct Class {
  void* free;                                      // the blocks given back, each holding the next one's address
  char* next;                                      // the rest of the page being given out
  char* end;
};
struct Thread {
  Class classes[kClasses];
  char* span;
  char* span_end;
};
inline thread_local Thread mine;                   // (all zero: no constructor, so no check at each use)

// What ended threads left, by class (class 0, which no block has: pages not yet given out). A thread in need of a page looks here first.
struct Rest {
  Class blocks;
  Rest* next;
};
inline std::atomic<Rest*> rests[kClasses];
inline std::atomic_flag rests_held = ATOMIC_FLAG_INIT;
struct Holding {
  Holding() { while (rests_held.test_and_set(std::memory_order_acquire)) {} }
  ~Holding() { rests_held.clear(std::memory_order_release); }
};

inline void leave_rest(std::size_t c, const Class& blocks) {
  if (blocks.free == nullptr && blocks.next == blocks.end) return;
  Rest* const rest = (Rest*)std::malloc(sizeof(Rest));
  if (rest == nullptr) return;
  rest->blocks = blocks;
  const Holding held;
  rest->next = rests[c].load(std::memory_order_relaxed);
  rests[c].store(rest, std::memory_order_relaxed);
}
inline bool take_rest(std::size_t c, Class& blocks) {
  if (rests[c].load(std::memory_order_relaxed) == nullptr) return false;
  Rest* rest;
  {
    const Holding held;
    rest = rests[c].load(std::memory_order_relaxed);
    if (rest == nullptr) return false;
    rests[c].store(rest->next, std::memory_order_relaxed);
  }
  blocks = rest->blocks;
  std::free(rest);
  return true;
}

struct Leaving {                                   // (made at the thread's first page, destroyed as the thread ends)
  bool here = false;
  ~Leaving() {
    Thread& t = mine;
    for (std::size_t c = 1; c < kClasses; ++c) leave_rest(c, t.classes[c]);
    leave_rest(0, {nullptr, t.span, t.span_end});
    t = Thread{};
  }
};
inline thread_local Leaving leaving;

inline bool ready() {
  int s = range_state.load(std::memory_order_acquire);
  if (s == 2) return true;
  if (s == 0 && range_state.compare_exchange_strong(s, 1)) {
    char* const r = cb::process_memory::reserve(kRange);
    range = r;
    range_state.store(r != nullptr ? 2 : 3, std::memory_order_release);
    return r != nullptr;
  }
  while ((s = range_state.load(std::memory_order_acquire)) == 1) {}
  return s == 2;
}

// The next kSpan bytes of the range, from its start; false when it is used up. (The count stops there: one that went on with each
// refusal came round to 0 in a 32-bit program, and gave memory in use out again.)
inline bool next_span(std::size_t& at) {
  at = range_used.load(std::memory_order_relaxed);
  do {
    if (at > kRange - kPage - kSpan) return false;
  } while (!range_used.compare_exchange_weak(at, at + kSpan));
  return true;
}

// More blocks of size class `c` for this thread, which has none, and the first of them; null when there is no more memory.
inline void* refill(Class& k, std::size_t c) {
  if (!ready()) return nullptr;
  Thread& t = mine;
  leaving.here = true;
  if (take_rest(c, k)) {
    void* const p = k.free != nullptr ? k.free : k.next;
    if (k.free != nullptr) k.free = *(void**)p;
    else k.next += c * kStep;
    return p;
  }
  Class pages;
  if (t.span == t.span_end && take_rest(0, pages)) {
    t.span = pages.next;
    t.span_end = pages.end;
  }
  if (t.span == t.span_end) {
    std::size_t at;
    if (!next_span(at)) return nullptr;
    if (!cb::process_memory::use(range + at, kSpan)) return nullptr;
    t.span = range + at;
    t.span_end = t.span + kSpan;
  }
  char* const page = t.span;
  t.span += kPage;
  class_of[(std::size_t)(page - range) / kPage] = (std::uint8_t)c;
  const std::size_t size = c * kStep;
  k.next = page + size;
  k.end = page + kPage / size * size;
  return page;
}

inline std::size_t rounded(std::size_t n) { return n == 0 ? kStep : (n + kStep - 1) / kStep * kStep; }

inline void* take(std::size_t n) {                 // n <= kLargest
  const std::size_t c = rounded(n) / kStep;
  Class& k = mine.classes[c];
  if (void* const p = k.free) {
    void* const following = *(void**)p;
    k.free = following;
#if defined(_M_X64) || defined(__x86_64__)
    _mm_prefetch((const char*)following, _MM_HINT_T0);   // (the next one taken: long out of the cache by now, and about to be written)
#endif
    return p;
  }
  if (k.next != k.end) {
    char* const p = k.next;
    k.next += c * kStep;
    return p;
  }
  return refill(k, c);
}

inline bool holds(const void* p) { return (std::size_t)((const char*)p - range) < kRange && range != nullptr; }

inline std::size_t give(void* p) {                 // returns the block's size
  const std::size_t c = class_of[(std::size_t)((char*)p - range) / kPage];
  Class& k = mine.classes[c];
  *(void**)p = k.free;
  k.free = p;
  return c * kStep;
}

}  // namespace small_blocks
