// build/x86link/link/run_state.cpp -- see run_state.hpp.
#include "build/x86link/link/run_state.hpp"

#include <atomic>

#include "build/x86link/link/linkstd.h"
#include "build/x86link/link/link.hpp"

namespace cb_wlink {

std::size_t RunState::next_slot() {
    static std::atomic<std::size_t> count = 0;   // (the slots' numbering: fixed for the process, not a run's state)
    return count++;
}

std::vector<std::shared_ptr<void>>& RunState::slots() {
    thread_local std::vector<std::shared_ptr<void>> all;
    return all;
}

void RunState::end_run() {
    // (newest first: a part made from another's constructor goes before the one it used)
    std::vector<std::shared_ptr<void>>& all = slots();
    while (!all.empty()) all.pop_back();
}

void RunState::abandon_run() {
    (void)new std::vector<std::shared_ptr<void>>(std::move(slots()));   // (kept for good: its owners may be half made)
    slots().clear();
}

Link& RunState::begin_run() {
    end_run();
    return part<Link>();   // the link's state, new: what were wlink's globals, as a fresh process had them
}

}  // namespace cb_wlink
