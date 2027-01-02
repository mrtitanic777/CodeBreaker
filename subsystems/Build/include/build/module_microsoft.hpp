// build/module_microsoft.hpp -- a 32-bit module's second build: the same recovered source, made with Microsoft's tools of the time.
//
//     const microsoft::Tools tools = *microsoft::tools_for(2, 23, "toolchains/microsoft/compilers");
//     const microsoft::Made made = microsoft::build(b, tools, out / "microsoft", 4);
//
// The build with WinCompiler leaves its working folder: a C file for each function rebuilt from C, the functions kept as their
// instructions in one assembly source, the data as C, and the linker's lines (module_build32.cpp). This one reads that folder and
// changes nothing in it. The C goes through Microsoft's compiler, the instructions through MASM (each function a source of its own, so
// that the linker can put it where the original has it), and Microsoft's linker puts all of it together in the original's order.
//
// Which tools: the original's header says what version of LINK made it, and that says which Visual C++ (tools_for).
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "build/module.hpp"
#include "core/bytes.hpp"
#include "formats/pe.hpp"
#include "formats/resources.hpp"

namespace cb::build::module::microsoft {

// The tools a module is made with.
struct Tools {
    std::string name;                      // "Visual C++ 2.0"
    std::filesystem::path compiler;        // the folder with CL.EXE
    std::filesystem::path linker;          // the folder with LINK.EXE
    std::filesystem::path libraries;       // the folder with LIBC.LIB
    std::filesystem::path assembler;       // ML.EXE
    std::filesystem::path resource_compiler;   // RC.EXE
    std::filesystem::path resources;       // CVTRES.EXE (empty: not there)
    std::vector<std::string> flags;        // the compiler's options for the functions
    bool has_int64 = true;                 // C 8.00 has no 64-bit integers
    std::string note;                      // what is not as the original had it ("" = nothing)
};

// The tools for an original whose header gives this version of the linker, of those in `compilers` (<compilers>/msvc-2.0/BIN ...) with
// MASM found beside it. UsageError naming the folder that is not there.
Tools tools_for(int linker_major, int linker_minor, const std::filesystem::path& compilers);

// A line of the build's assembly source (NASM's spelling) as MASM writes it. A label, a comment or an empty line comes back as it is.
std::string masm_line(std::string_view line);
// The build's header (m.h) as Microsoft's compiler takes it: `imports` are the C names of the functions other modules have. A C++ method, which
// OpenWatcom is told of by a `#pragma aux`, is a __fastcall whose second argument, the one in EDX, means nothing.
std::string header_for(std::string_view header, const std::set<std::string>& imports, bool has_int64);
// The text of a C file that defines a function, its heading as `header` (the build's, with its pragmas) says it takes its arguments.
std::string function_for(std::string_view text, std::string_view header);
// A C file whose functions the compiler puts in the code section `section`.
std::string in_section(std::string_view text, std::string_view section);
// An object whose section `section` is code, as the compiler marks one: MASM 6.11 marks every segment but its own .CODE as data, and the linker
// makes two sections of one name that are not alike.
Bytes marked_as_code(Bytes object, std::string_view section);
// A linked file whose sections have the rights the original's have. These linkers make the imports, the exports and the resources writable and each
// process's own: above 80000000, in the memory all of them share, that stopped Windows 95 as it started (USER32), and a driver's code and data are no
// longer kept in memory. Of the program's own variables only the last is taken over: which of them are shared the build says itself.
Bytes with_rights_of(Bytes image, const formats::pe::Image& original);
// Whether the function a C file defines is declared with a result and has a `return;` without one: what the original left in EAX there, its C
// does not say. It is right only by what the compiler it was checked with happens to leave there.
bool leaves_out_its_result(std::string_view text);

// The module and the function (a name or a number) of an import as the linker's list says them: `'WINSPOOL.DRV'.'ClosePrinter'`, `'KERNEL32'.35`.
std::pair<std::string, std::string> imported_from(std::string_view s);

// An export: its number, its name ("" = by number alone) and the symbol it is.
struct Exported {
    std::uint32_t ordinal = 0;
    std::string name, symbol;
};
// The .DEF's lines for them. Microsoft's linker takes two lines with one name for one export, so numbers that share a function each get a name
// (KERNEL32's 1 to 9). A name with an @ is written with a $, and noted in `linked_as`: {as written: the name}.
std::vector<std::string> export_lines(const std::vector<Exported>& exports, std::map<std::string, std::string>& linked_as);

// The C of a variable all processes share, when a module has others too: in a section of its own (`CBSHARED`). Any other text comes back as it is.
std::string shared_apart(std::string_view definition);

// The names in each piece the assembly source is cut into for the linker, one source each. A function whose instructions run on into the
// next one (`mov cl, 10` before the body that several share) is one piece with it: the linker fills up between pieces, and the filling would run.
std::vector<std::vector<std::string>> assembly_pieces(std::string_view source);

// The exports of a linked file under other names, as long as those they have: the texts, and the table of them, which is in their order.
void rename_exports(Bytes& data, const std::map<std::string, std::string>& names);

// An import of the module, and the linker's symbols that mean it (`_CloseHandle@4`).
struct Import {
    std::string name;                      // "" = by number
    std::uint16_t number = 0;              // the number, or the hint
    std::set<std::string> symbols;
};
struct ImportedModule {
    std::string name;                      // "KERNEL32.dll"
    std::vector<Import> imports;
};
// A COFF object that holds the import table: a slot for each import (`__imp__CloseHandle@4`), and for the symbols in `called` a jump
// through theirs.
Bytes import_object(const std::vector<ImportedModule>& modules, const std::set<std::string>& called);
// Several objects as one: every section, symbol and relocation of each, in their order.
Bytes join_objects(const std::vector<Bytes>& objects);
// A COFF object with the symbol `from` under the name `to`, which is as long.
Bytes with_symbol_renamed(Bytes object, std::string_view from, std::string_view to);
// The symbols a linker says the module has and the compiler's library has too (LNK2005 of something in LIBC.LIB).
std::set<std::string> also_in_library(std::string_view said);

// Resources as a 32-bit .RES file, each as its own bytes.
Bytes resource_file(const std::vector<formats::resources::Resource>& all);

// What a build came to.
struct Made {
    std::optional<std::filesystem::path> image;
    std::size_t compiled = 0, assembled = 0;             // functions from C, and pieces from their instructions
    std::size_t compiled_same = 0, assembled_same = 0;   // of them, those with the original's bytes (addresses apart)
    std::uint64_t size = 0, original_size = 0;
    std::size_t resources = 0, resources_same = 0;
    std::vector<std::string> notes;
    std::vector<std::string> kept_c, refused_c;          // the functions whose C the compiler took, and those whose it did not
    std::vector<std::string> without_result;             // not given to it: their C leaves out their result (leaves_out_its_result)
    std::vector<std::string> problems;                   // what kept it from linking
    std::vector<std::string> assembled_different;        // pieces whose bytes MASM wrote otherwise
    std::vector<std::string> better_in_cpp;              // not in kept_c: the C++ has the original's code and their C has not (the next build has them as
                                                         // instructions, and the C++ takes the place of those)
    std::size_t from_cpp = 0;                            // functions from the program's C++ (microsoft_cpp.hpp), in place of their C or their instructions
    std::size_t cpp_the_same = 0;                        // functions of the C++ with the original's code (the more: those the build has no piece of their own for)
    std::string report(const Tools& tools) const;
};
// Build `b` (built with WinCompiler: its working folder is read) with `tools` in `folder`, which is made new. `workers`: tools run at once. `cpp`: the source of a
// C++ program, {file name, text}, whose functions are taken where they have the original's code.
Made build(const Built& b, const Tools& tools, const std::filesystem::path& folder, int workers, const std::vector<std::pair<std::string, std::string>>& cpp = {});

}  // namespace cb::build::module::microsoft
