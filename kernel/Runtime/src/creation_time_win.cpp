// The Windows implementation of core/creation_time.hpp.
#ifdef _WIN32
#include "core/creation_time.hpp"

#include <windows.h>

namespace cb::fs {

std::optional<std::filesystem::file_time_type> creation_time(const std::filesystem::path& p) {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &data) == 0) return std::nullopt;
    const auto units = static_cast<long long>(data.ftCreationTime.dwHighDateTime) << 32 | data.ftCreationTime.dwLowDateTime;
    // (100 nanoseconds from 1601 on: what this clock counts, too)
    return std::filesystem::file_time_type(std::filesystem::file_time_type::duration(units));
}

}  // namespace cb::fs
#endif
