// decompile/engine/governor_account.hh -- the counting the binary's operator new and delete do for the governor.
//
// governor_memory.cc has those operators for a binary that only runs the engine (decompiler.exe, Core.dll). A program that does other work in the
// same process has its own (app/Windows/allocator_main.cpp), and counts with these.
#pragma once

#include <cstddef>

namespace governor {

inline thread_local long long untold = 0;      // (each thread counts for itself, and tells the account every 64 KB)
inline thread_local bool analysing = false;    // this thread has a place in the account (claim_slot)
extern bool counts_all;                        // every thread's memory counts, not only the analysing ones'
void tell();
inline void count(long long n) {
  untold += n;
  if (untold > 65536 || untold < -65536) tell();
}

const std::size_t kBig = 1 << 20;
bool refuse(std::size_t n);                    // for a piece larger than kBig: it would take the function past the budget

void in_shared_process();                      // counts_all off: said before the engine starts

}  // namespace governor
