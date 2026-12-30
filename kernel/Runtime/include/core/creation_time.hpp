// core/creation_time.hpp -- when a file or folder was made, which std::filesystem does not say.
#pragma once

#include <filesystem>
#include <optional>

namespace cb::fs {

// Nothing where the path does not exist. Where the system does not keep it, the time of the last change.
std::optional<std::filesystem::file_time_type> creation_time(const std::filesystem::path& p);

}  // namespace cb::fs
