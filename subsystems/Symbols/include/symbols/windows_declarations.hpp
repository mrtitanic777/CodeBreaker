// symbols/windows_declarations.hpp -- the list of what Windows declares that CodeBreaker carries: functions, structures, pointer
// types and constants (config/knowledge/windows/declarations: windows32.txt and windows16.txt).
//
//     const Declarations list = windows_declarations::read(folder / "windows32.txt");
//     list.functions.find("GetDlgItem")   the same Prototype a header gives (symbols/prototypes)
//
// Text, an entry a line, its cells apart by tabs; the first cell says what it is:
//
//     F  name  result  convention  marker  header  dll  note  then for each parameter: type  name
//        (dll: of a 16-bit function the module and its number there, KERNEL.3. The import libraries of the SDKs and the DDK have the same, but
//        where the note says "only by the DLL"; "the program's own" is WinMain. A name may stand twice, for two DLLs that have their own function of it: the first one is
//        what the name means where no DLL is given)
//     X  name  module.number                          a 16-bit function or value of a DLL that no header declares
//     W  name  bytes  header                          a type that is no structure and takes more than 4 bytes as an argument (GLdouble)
//     S  name  size  alignment  then for each field: offset  size  p (a pointer) or -  name  C type
//     S  name  -                                      a structure whose layout is not known
//     D  name  then for each field: type  name  count   a 16-bit structure by its declared types
//     P  pointer type  the structure it points at
//     C  name  number  header  "later" for one no header of 1995 has and by which no number is to be named
//     end  number of the lines before it  their SHA-256       the last line of each of the four lists of the folder
//        (after a change by hand: node tools/tests/windows_lists.cjs)
//
// The order of the entries is the order the readers go through them in.
//
// Where two headers declare a name differently, the Windows 95 SDK decides, then the Windows 95 DDK, then Visual C++ 2.0; the Windows 10 SDK
// only for what none of them has. In 16 bits it is the DDK, then Visual C++ 1.52c. The offsets and sizes of the structures are what a
// compiler of the time answers for them (a newer one for the Windows 10 SDK's); a union or a bit field is left out, and what no compiler
// answered stands without a layout.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "symbols/prototypes.hpp"
#include "symbols/sdk_structs.hpp"

namespace cb::symbols::windows_declarations {

struct Constant {
    std::string name;
    std::uint32_t value = 0;
    std::string header;   // the header's file name, lower case
    bool later = false;   // newer than Windows 95: in a program of its time the number means something else
    friend bool operator==(const Constant&, const Constant&) = default;
};

// A structure as it is declared, for the 16-bit source form: its fields follow one another without gaps.
struct DeclaredField {
    std::string type;
    std::string name;
    int count = 1;
    friend bool operator==(const DeclaredField&, const DeclaredField&) = default;
};
struct DeclaredStructure {
    std::string name;
    std::vector<DeclaredField> fields;
    friend bool operator==(const DeclaredStructure&, const DeclaredStructure&) = default;
};

struct Declarations {
    prototypes::PrototypeMap functions;
    sdk_structs::HeaderStructs structures;
    std::vector<DeclaredStructure> declared;
    std::vector<Constant> constants;
    std::map<std::string, int, std::less<>> wide_types;   // the bytes of a type of the W entries
};

// The two lists of a folder.
std::filesystem::path list32(const std::filesystem::path& folder);
std::filesystem::path list16(const std::filesystem::path& folder);

// The text of one of the folder's lists (windows32, windows16, declared32, declared16), without its last line. Throws NotFoundError when
// it is not there and IoError when it is empty, cut off or changed: without its entries the programs would go on and judge wrongly.
std::string text_of(const std::filesystem::path& file);
// Throws as text_of() does unless all four lists of the folder are there and whole. What works on a module of Windows asks this before it starts:
// later on, a failure at one function is only noted, and the work goes on.
void check_folder(const std::filesystem::path& folder);
// `entries` with the last line text_of() asks for.
std::string with_end(std::string entries);

// Which entries are wanted. The lists are long: whoever needs one kind of entry leaves the others out, and they take no memory.
struct Wanted {
    bool functions = true;    // F
    bool structures = true;   // S, P
    bool constants = true;    // C
    bool others = true;       // W, D
};
// The entries of a list's text, without its last line. Throws FormatError for a line that is none (at: the line's number).
Declarations parse(std::string_view text, const Wanted& wanted = {});
// A list's file (text_of); an empty path has no entries.
Declarations read(const std::filesystem::path& file, const Wanted& wanted = {});
// The text parse() reads.
std::string write(const Declarations& list);

}  // namespace cb::symbols::windows_declarations
