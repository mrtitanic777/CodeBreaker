// ObjectPath: a namespace path split into its names, \Modules\lz32.dll -> {"Modules", "lz32.dll"}.
#pragma once

#include "CbStatus.h"

#include <string_view>
#include <vector>

namespace Core {

constexpr std::size_t MaximumPathLength = 4096;

// Splits `path` into its names. A path starts with '\'; "\" alone is the root (no names). A name is 1 to
// CB_OBJECT_NAME_LIMIT characters with no '\' and no control character. Returns CB_STATUS_OBJECT_NAME_INVALID otherwise.
CbStatus SplitPath(std::string_view path, std::vector<std::string_view>& names);

bool IsValidName(std::string_view name);

}  // namespace Core
