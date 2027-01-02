// build/microsoft_cpp.hpp -- the C++ of a 32-bit program in its build with Microsoft's tools (module_microsoft.hpp).
//
// A C++ program's source is written class by class (decompile/cpp_files.hpp), in the C++ of before 1998. Microsoft's compiler makes objects of
// those files, and each function whose code is the original's, byte for byte, with names in the fields a linker fills in that are not known to be
// at another address than the original's, is the program's function in the build. The others stay what they were in it: C, or their instructions.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/bytes.hpp"
#include "formats/pe.hpp"

namespace cb::build::module::microsoft {

// A function of the C++ with the original's code.
struct CppFunction {
    std::string symbol;                    // the compiler's name for it: `?sub_001740@CDialog@@QAEHH@Z`
    std::string file;                      // the source file it is in
    Bytes code;
    std::map<std::uint32_t, std::string> fields;   // where the linker fills in an address, and of what
};

// Where the functions of a C++ source file are in the original (RVAs), by what the compiler's names for them begin with: `?name@Class@@`,
// `??0Class@@` (a constructor), `??1Class@@` (a destructor), `_sub_001000`. The source says it: `// at 0x401740` behind a heading, or the
// number in a name.
std::map<std::string, std::set<std::uint64_t>> places_of_functions(std::string_view source, std::uint64_t image_base);
// What `places_of_functions` calls the function of a compiler's name.
std::string name_without_types(std::string_view symbol);
// Takes the functions out of `lines` in which the compiler found errors (`said`: its output, `file`: the source as it names it). How many.
std::size_t without_refused(std::vector<std::string>& lines, std::string_view file, std::string_view said);
// The functions of an object that have the original's code at one of their places, by that place. `all`: the places of the whole program's
// functions, those its calls name.
std::map<std::uint64_t, CppFunction> functions_with_the_originals_code(ByteView object, const std::map<std::string, std::set<std::uint64_t>>& places,
                                                                       const std::map<std::string, std::set<std::uint64_t>>& all, const formats::pe::Image& original);
// Where the C runtime starts, before main, what makes the source's objects outside the functions (RVAs): `// made before main, at 0x42999a`
// over an object's definition.
std::set<std::uint64_t> starts_before_main(std::string_view source, std::uint64_t image_base);
// The functions the compiler made of those objects (`_$E1`, numbers without a meaning) that have the original's code, by their place: each
// where a start hands on to, with the object of that place and the other made functions where the original has them.
std::map<std::uint64_t, CppFunction> functions_of_objects(ByteView object, const std::set<std::uint64_t>& starts, const formats::pe::Image& original);
// The object `instructions`, which MASM made of a function's instructions, with the function's code as the C++ has it: in its fields are the
// symbols the build knows the addresses by. Empty: the two are not one function (the length, or a field of one that the other has not).
Bytes object_of_cpp(const Bytes& instructions, const CppFunction& function);

struct CppMade {
    std::map<std::uint64_t, CppFunction> functions;   // by RVA
    std::size_t refused = 0;                          // functions the compiler did not take
    std::vector<std::string> not_compiled;            // files of which nothing came, and why
};
// What compile_cpp asks of its caller, all in the compiler's folder.
struct CppTools {
    // the compiler run on one source file: whether it made the object, and what it said
    std::function<std::pair<bool, std::string>(const std::vector<std::string>& flags, const std::string& source, const std::string& object)> compile;
    std::function<void(const std::string& name, const std::string& text)> write;
    std::function<Bytes(const std::string& name)> read;
};
// Compile the source files of `files` ({name, text}; the headers among them are only read) with each of `ways`, the compiler's options: a
// program's files were not all made with the same.
CppMade compile_cpp(const std::vector<std::pair<std::string, std::string>>& files, const std::vector<std::vector<std::string>>& ways,
                    const formats::pe::Image& original, const CppTools& tools, int workers);

}  // namespace cb::build::module::microsoft
