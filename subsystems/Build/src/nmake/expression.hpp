// The condition of !IF.
#pragma once

#include <functional>
#include <string>
#include <string_view>

namespace cb::build::nmake {

struct Questions {
    std::function<bool(const std::string& name)> is_defined;
    std::function<bool(const std::string& path)> exists;
    std::function<int(const std::string& command)> exit_code;       // [command]
};

// `text` has its macros worked out already.
bool is_true(std::string_view text, const Questions& questions);

}  // namespace cb::build::nmake
