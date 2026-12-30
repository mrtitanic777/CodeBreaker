// core/crash_dump.hpp -- a program that dies leaves behind what it was doing, for one that crashes seldom.
#pragma once

#include <filesystem>

namespace cb {

// From here on a crash of this program, on any of its threads, leaves crash-<process>.txt (what it was, and the stack of every thread as modules and offsets
// into them) and crash-<process>.dmp (a minidump) in `folder`. Off Windows nothing is written, and
// nothing where the stack pointer itself is wrong: Windows then ends the process without telling it.
void write_crashes_to(const std::filesystem::path& folder);

}  // namespace cb
