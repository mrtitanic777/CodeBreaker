// c_library_link.hpp -- our own C library (c_library.hpp) for a link that failed because it found none.
#pragma once

#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "build/c_library.hpp"
#include "build/tool_run.hpp"
#include "core/fs.hpp"

namespace cb::build::c_library {

// Whether ours stands in for a library of this name, which is Microsoft's name for its C library: LIBC, LIBCMT, MSVCRT, each also with D for the debugger, in 16 bits
// SLIBCE and its like (the memory model's letter in front; E, 7 or A for the floating point, W behind them for Windows), and OLDNAMES. With .lib, in small or large letters, without a folder: a library that a makefile names by its folder is that one or none.
bool stands_in_for(std::string_view library, Processor processor = Processor::i386);

// What has been made for one link so far. The linker runs, says what it misses, and runs again with more.
class LibraryForLink {
public:
    explicit LibraryForLink(Processor processor) : processor_(processor) {}
    // Makes what these messages of the linker miss. Whether there was anything that is not in folder() yet.
    bool add(const std::string& said);
    bool is_used() const { return place_.has_value(); }
    // Where the libraries are, to be searched behind the program's own. Only when it is used.
    const std::filesystem::path& folder() const { return place_->path(); }

private:
    void write(const std::string& library, const std::vector<Object>& objects) const;

    Target target() const;

    Processor processor_;
    std::optional<fs::ScopedTempDir> place_;
    std::string first_;                     // the first library asked for has all that is needed; the others are there, no more
    std::set<std::string> libraries_, symbols_;
    std::vector<Object> objects_;
};

}  // namespace cb::build::c_library
