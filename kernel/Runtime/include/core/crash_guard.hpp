// core/crash_guard.hpp -- runs an operation so that a crash in it (a bad address, the stack used up, a division by zero) comes back as
// a code, and the rest of the program goes on.
//
//     const std::uint32_t crash = cb::run_guarded([](void* context) { ... }, &work);
//
// What the operation held is lost: whatever it was working on must not be used again. C++ exceptions pass through. On a system other
// than Windows the operation simply runs, and a crash ends the process.
#pragma once

#include <cstdint>

namespace cb {

// 0 when `operation(context)` returned, else what the crash was, as Windows numbers it (0xC0000005 ...).
std::uint32_t run_guarded(void (*operation)(void*), void* context);

}  // namespace cb
