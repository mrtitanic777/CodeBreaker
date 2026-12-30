// c_library.cpp -- see c_library.hpp.
#include "build/c_library.hpp"

#include <cstddef>
#include <span>

namespace cb::build::c_library {

// Generated from config/clib/include (cmake/Build.cmake).
struct EmbeddedHeader {
    const char* file;
    const char* text;
};
extern const EmbeddedHeader kHeaders[];
extern const std::size_t kHeaderCount;

const std::vector<File>& headers() {
    static const std::vector<File> all = [] {
        std::vector<File> out;
        for (const EmbeddedHeader& h : std::span(kHeaders, kHeaderCount)) out.push_back({h.file, h.text});
        return out;
    }();
    return all;
}

}  // namespace cb::build::c_library
