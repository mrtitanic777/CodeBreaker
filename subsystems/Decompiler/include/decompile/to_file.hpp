// decompile/to_file.hpp -- one program decompiled and its source written, as `codebreaker decompile` does for each it is given.
#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "decompile/decompiler.hpp"

namespace cb::decompile::decompiler {

struct Destination {
    std::optional<std::filesystem::path> file;   // where the source goes; without one, the program's own project folder
    bool by_class = false;                       // a C++ program as a header and a source file a class, beside it
    bool name_by_language = false;               // `file` ends in .c, and is .cpp for a C++ program
};

struct ToFile {
    std::vector<std::filesystem::path> written;   // the source first (with by_class: the classes' files), then what goes with it
    std::string line;                             // "<program>: <n> of <m> functions -> <file>"
};

ToFile decompile_to_file(Decompiler& decompiler, const store::converted::Store& converted, const std::filesystem::path& module, const Destination& to);

}  // namespace cb::decompile::decompiler
