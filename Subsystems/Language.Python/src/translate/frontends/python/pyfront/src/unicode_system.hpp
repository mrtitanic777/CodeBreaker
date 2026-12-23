// unicode_system.hpp -- the part of unicode.cpp that each operating system answers in its own way (Windows/, Posix/).
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace pyfront::uni {

// Appends a code point as UTF-8 (unicode.cpp).
void encode(std::string& out, uint32_t cp);

// `bytes` in the code page Python calls `key` (lower case, letters and digits only) as UTF-8; false for one it does not know.
bool page_to_utf8(const std::string& key, std::string_view bytes, std::string& out);

}  // namespace pyfront::uni
