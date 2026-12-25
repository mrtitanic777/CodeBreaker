// An analysis that crashed: the decompiler's analysis of one function may go wrong without the rest being harmed, so it runs guarded
// (core/crash_guard.hpp), and what it was working on is not used again.
#pragma once

#include <cstdint>

#include "core/crash_guard.hpp"

namespace Core {

// `code`: what the crash was, as Windows numbers it.
struct AnalysisCrash {
    std::uint32_t code;
};

}  // namespace Core
