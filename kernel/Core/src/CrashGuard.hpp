// CrashGuard: runs an operation so that a crash in it (a bad address, the stack used up, a division by zero) comes back as a code.
// It is for the decompiler, whose analysis of one function may go wrong without the rest being harmed. What the operation held is
// lost, so whatever it was working on is not used again. C++ exceptions pass through. Where the compiler cannot do this (MinGW,
// other systems) the operation simply runs, and a crash ends the process.
#pragma once

#include <cstdint>

namespace Core {

// 0 when `operation(context)` returned, else what the crash was, as Windows numbers it (0xC0000005 ...).
std::uint32_t RunGuarded(void (*operation)(void*), void* context);

// An analysis that crashed: `code` as above.
struct AnalysisCrash {
    std::uint32_t code;
};

}  // namespace Core
