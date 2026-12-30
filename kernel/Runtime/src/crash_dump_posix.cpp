// The POSIX implementation of core/crash_dump.hpp: the system writes a core file where it is set up to.
#ifndef _WIN32
#include "core/crash_dump.hpp"

namespace cb {

void write_crashes_to(const std::filesystem::path&) {}

}  // namespace cb
#endif
