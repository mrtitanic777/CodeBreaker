// Tests of the builds with Open Watcom's tools (CB_OWN_FRONT=0).
#pragma once

#include "core/testing.hpp"
#include "toolchain/watcom.hpp"

namespace cb::testing {

// The variable is read once in a process: own_build_test.cpp starts these tests again with it.
inline void needs_open_watcoms_tools() {
    if (toolchain::watcom::is_replaced()) throw Skipped("is about Open Watcom's tools: runs with CB_OWN_FRONT=0");
}

}  // namespace cb::testing
