// build/x86masm/run.cpp -- see run.h.
#include "build/x86masm/run.h"

#include <atomic>

namespace cb_wasm {

namespace {

Run*& current() {
    thread_local Run* run = nullptr;
    return run;
}

}  // namespace

Run::Run() : before(current()) { current() = this; }

Run::~Run() {
    // (a part may use one made before it until it goes: they go in the order of their slots, last first)
    while (!parts.empty()) parts.pop_back();
    current() = before;
}

Run& Run::now() { return *current(); }

std::size_t Run::next_slot() {
    static std::atomic<std::size_t> count = 0;   // (the slots' numbering: fixed for the process, not a run's state)
    return count++;
}

}  // namespace cb_wasm
