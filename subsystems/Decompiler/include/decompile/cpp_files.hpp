// decompile/cpp_files.hpp -- a recovered C++ program as the files its classes were written in: a header and a source file a class.
//
//     const auto files = cpp_files::by_class(out.text, layout, "popcapgame1");
//
//     popcapgame1.h       what every file reads: the helpers, the forward declarations, the globals (declared), the prototypes; each class's
//                         definition is an #include of its own header, where the class stood
//     Widget.h            class Sexy::Widget, as it was written in the whole text
//     Widget.cpp          its member functions, and the free functions named for it (Widget__Draw: a method the class model did not take)
//     popcapgame1_data.cpp  the globals' definitions, with their values
//     popcapgame1.cpp     every other function, and what was written after the last (the linker's aliases)
//
// Nothing is rewritten but the globals (declared in the header, defined once): the files compile as the whole text did.
#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "l2/backends/cpp17_tree/native.hpp"

namespace cb::decompile::cpp_files {

// Where the writer put things in the text (translate::cpp17tree::native::Output's spans, classes and globals).
struct Layout {
    std::vector<translate::cpp17tree::native::Span> bodies;    // every function body, in the order written; a member's name `ns::Class::member`
    std::vector<translate::cpp17tree::native::Span> classes;   // every class's definition, named by its qname
    std::size_t globals_first = 0, globals_last = 0;           // the globals' lines (0: none)
};

// The files, each (name, text). Empty when the program has no class (the whole text is the program's one file).
// `data_in_assembly`: the program's data block is <stem>_data.asm, and every place in it a variable of its own (without it: for a compiler of before 1998,
// CB_CPP_BEFORE_1998 -- one that reads `block + offset` in two steps).
std::vector<std::pair<std::string, std::string>> by_class(std::string_view text, const Layout& layout, const std::string& stem, std::optional<bool> data_in_assembly = std::nullopt);

}  // namespace cb::decompile::cpp_files
