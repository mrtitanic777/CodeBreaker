// The POSIX implementation of core/creation_time.hpp.
#ifndef _WIN32
#include "core/creation_time.hpp"

#include <fcntl.h>
#include <sys/stat.h>

#include <chrono>
#include <system_error>

namespace cb::fs {

std::optional<std::filesystem::file_time_type> creation_time(const std::filesystem::path& p) {
#ifdef STATX_BTIME
    struct statx found {};
    if (statx(AT_FDCWD, p.c_str(), 0, STATX_BTIME, &found) == 0 && (found.stx_mask & STATX_BTIME) != 0) {
        const std::chrono::sys_time<std::chrono::nanoseconds> at{std::chrono::seconds(found.stx_btime.tv_sec) + std::chrono::nanoseconds(found.stx_btime.tv_nsec)};
        return std::chrono::time_point_cast<std::filesystem::file_time_type::duration>(std::chrono::clock_cast<std::chrono::file_clock>(at));
    }
#endif
    std::error_code error;
    const auto changed = std::filesystem::last_write_time(p, error);
    return error ? std::nullopt : std::optional(changed);
}

}  // namespace cb::fs
#endif
