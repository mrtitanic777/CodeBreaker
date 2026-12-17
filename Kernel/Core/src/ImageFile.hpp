// ReadImageFile: a whole file's bytes through Platform, for a driver to read an image from.
#pragma once

#include "CbStatus.h"

#include <cstdint>
#include <vector>

namespace Core {

constexpr std::uint64_t MaximumImageSize = 1ull << 30;  // 1 GiB

CbStatus ReadImageFile(const char* path, std::vector<std::uint8_t>& bytes);

}  // namespace Core
