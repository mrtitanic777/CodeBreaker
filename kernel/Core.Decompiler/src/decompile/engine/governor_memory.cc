// decompile/engine/governor_memory.cc -- operator new and delete of a binary that only runs the engine: the small blocks, and every byte counted.
#include <cstdlib>
#include <new>

#include "decompile/engine/governor_account.hh"
#include "decompile/engine/small_blocks.hh"

void* operator new(std::size_t n) {
  if (n <= small_blocks::kLargest) {
    if (void* const p = small_blocks::take(n)) {
      governor::count((long long)small_blocks::rounded(n));
      return p;
    }
  }
  if (n > governor::kBig && governor::refuse(n)) throw std::bad_alloc();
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
