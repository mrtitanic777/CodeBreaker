// build/source_form.hpp -- a built module's source form: its sources alone, in one folder, with a makefile.
//
//     SourceForm f = source_form::write(input);            <build folder>/source: every source the link used, m.lnk, makefile
//     std::string why = source_form::check(f, ow, scratch, image);   "" when a copy of it makes `image`, byte for byte
//
// The build's folder is its working area: trial compiles, the error listings of what did not compile, the cache's objects, the
// probes. The source form holds only what the image is made from -- each object's source as it was when that object was made
// (the build compiles some functions more than once), the header, the definition and resource files, the DOS stub carried from
// the original -- and a `makefile` (for wmake, or for our nmake where our own compiler built the module) that makes each object with the tool and the options the build used, and links them
// with `codebreaker link` (x86link, the linker the build used). No path in it is absolute: the libraries are found under %WATCOM%.
//
// The names a person reads replace the build's placeholders where they are known and free: an import the module calls by number
// (`KERNEL_18`) by the name its exporting module gives it (`GlobalLock`), an internal function (`sub_3_0488`) by the name the
// corpus's symbol store gives it. A name changes no code: the image the form links is the build's image.
#pragma once

#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "build/functions.hpp"
#include "toolchain/watcom.hpp"
#include "symbols/windows_declarations.hpp"

namespace cb::build::source_form {

// A structure the SDK's 16-bit header declares (`typedef struct tagRECT { int left; ... } RECT;`), as its bytes lie (packed).
struct SdkField {
    std::string type, name;
    int offset = 0, size = 0, count = 1;   // count: the elements of an array field (size: all of them)
};
struct SdkStructure {
    std::string name;
    int size = 0;
    std::vector<SdkField> fields;
};

struct Input {
    std::filesystem::path build_folder;   // where the build linked m.dll
    std::string module;                   // the original's file name ("ver.dll")
    std::vector<std::string> link_lines;  // m.lnk as linked
    // How the build made an object (by its path); nullopt for one it did not note.
    std::function<std::optional<functions::MadeObject>(const std::filesystem::path& object)> made;
    std::map<std::string, std::string> stem_function;   // object stem ("s03/f0000") -> the one function it holds
    std::map<std::string, std::string> names;           // build symbol (C spelling: KERNEL_18, sub_3_0488) -> the name to write
    // an exported function's parameters as the SDK declares it ({function: (type, name) in the header's order})
    std::map<std::string, std::vector<std::pair<std::string, std::string>>> parameters;
    // a function's locals by what they hold (decompile/locals16: {function: {placeholder: name}})
    std::map<std::string, std::map<std::string, std::string>> locals;
    // a function's variables by their SDK types (decompile/locals16::types: {function: {variable: HWND}})
    std::map<std::string, std::map<std::string, std::string>> local_types;
    // an import declared __pascal by the SDK's types ({build symbol: (result type, parameters' types)}: decompile Module16::import_sdk)
    std::map<std::string, std::pair<std::string, std::vector<std::string>>> import_sdk;
    // the SDK's structures (sdk_structures of the list of Windows' declarations): a local byte array of one is declared so (structure_locals)
    std::map<std::string, SdkStructure> sdk_structures;
    // the imports declared __pascal (decompile/calls16): their link symbol is the written name in capitals
    std::set<std::string> pascal_imports;
    // the resources: the script, its compiled form the link binds, the files the script reads (relative to the build folder)
    std::optional<std::filesystem::path> rc, res;
    std::vector<std::filesystem::path> resource_files;
    std::vector<std::filesystem::path> carried;          // other files linked as they are (stub.exe), relative to the build folder
    std::vector<std::filesystem::path> documents;        // written beside the sources, not made (the .def, the public header)
    std::string libpath = "lib286\\win";                // the libraries under %WATCOM%
    bool own_front = false;                             // the build used CodeBreaker's own compiler and assembler
    bool own_resources = false;                         // the resources that were linked are of CodeBreaker's resource compiler
};

struct SourceForm {
    std::filesystem::path folder;
    bool own_front = false;                       // built by CodeBreaker's own compiler: the makefile is for our nmake
    std::size_t c_files = 0, asm_files = 0;
    std::map<std::string, std::string> renamed;   // build symbol -> written name
    std::size_t named_parameters = 0;             // a<N> placeholders given the SDK's parameter name
    std::map<std::string, std::map<std::string, std::string>> parameters_named;   // function -> {a<N>: name}
    std::size_t named_locals = 0;                 // placeholder locals given the name of what they hold
    std::size_t structured_locals = 0;            // local byte arrays declared as the SDK's structures (structure_locals)
    std::size_t sdk_imports = 0;                  // imports declared with the SDK's types (in m.h)
    std::size_t typed_variables = 0;              // variables declared with the SDK's type of what they hold or are passed as
    std::set<std::string> sdk_types;              // ... those types (m.h defines them)
    std::vector<std::string> missing;             // objects the link uses whose making the build did not note
};

// The declarations `<type of a word> <variable>;` of the variables `types` names, each line's type made the SDK's ({variable: HWND});
// how many. `used` gathers the types written; `retyped` the variables ({variable: type}).
std::size_t retype_declarations(std::string& text, const std::map<std::string, std::string>& types, std::set<std::string>* used,
                                std::map<std::string, std::string>* retyped = nullptr);
// The prototype of `function` in a header (`int f(int a1, int a2);`), each parameter `types` names declared with its type (a parameter
// retyped in the function's own text is so in its prototype, which the definition must agree with); how many.
std::size_t retype_prototype(std::string& header, std::string_view function, const std::map<std::string, std::string>& types);
// The header's declarations `extern <type> __far __pascal <import>(<types>);` of the imports `sdk` names, each type the SDK's where it is
// one name of as many words as the declaration's (a handle, an int: one; a DWORD, a LONG: two; LPSTR, LPRECT: a far pointer); how many
// declarations changed. `used` gathers the SDK's names written. The build declares every result as two words: one the SDK declares void
// is so where nothing reads it (not in `read`: valued_calls), one of two words by the SDK's name; one of a word stays two words (the
// compiler keeps a value in DX across a call of one word: other code).
std::size_t sdk_import_declarations(std::string& header, const std::map<std::string, std::pair<std::string, std::vector<std::string>>>& sdk,
                                    std::set<std::string>* used, const std::set<std::string>* read = nullptr);
// The functions of `symbols` a C text calls other than as a statement of its own (its result read), added to `read`. The decompiler
// writes each statement on a line of its own.
void valued_calls(std::string_view text, const std::set<std::string>& symbols, std::set<std::string>& read);
// The declared structures whose every field has a size this knows (a word type, a far pointer, another such structure before it).
std::map<std::string, SdkStructure> sdk_structures(std::span<const symbols::windows_declarations::DeclaredStructure> declared);
// The definition the source form's header writes of one (`typedef _Packed struct tagRECT { int left; ... } RECT;`); `used` gathers
// the SDK's type names its fields are written with.
std::string sdk_structure_definition(const SdkStructure& s, const std::map<std::string, SdkStructure>& structures, std::set<std::string>* used);

// A function's local byte arrays declared as the SDK's structures they are (`BYTE axStack_e [8];` -> `RECT axStack_e;`): an array
// passed to Windows functions only where the prototype's parameter is a far pointer to one structure (LPRECT), of that structure's
// size, its every other use a read or write of one of the structure's fields, at the field's offset and of its size
// (`(*(int *)((BYTE *)axStack_e + 0x4))` -> `axStack_e.right`, a field of the other signedness read through a cast of it). The
// passes become `&axStack_e`. `params`: {import as written: its prototype's parameter types}; `typed` gathers {variable: structure}.
std::size_t structure_locals(std::string& text, const std::map<std::string, SdkStructure>& structures,
                             const std::map<std::string, std::vector<std::string>>& params, std::map<std::string, std::string>* typed);

// The header's definitions of the SDK's types (HWND as a WORD, BOOL as an int), where windows.h is not included; "" for none.
// `structures`: the definitions of the SDK's structures written, in an order each is defined before one that holds it.
std::string sdk_type_definitions(const std::set<std::string>& types, const std::vector<std::string>& structures = {});

// Write the source form into <build folder>/source (made afresh).
SourceForm write(const Input& in);

// Make the form with wmake, or with our nmake (own_front), in `scratch` (a copy, made afresh and removed after) and compare what it links with `image`: "" when
// they are the same bytes, else what differed.
std::string check(const SourceForm& form, const toolchain::watcom::OpenWatcom& ow, const std::filesystem::path& scratch,
                  const std::filesystem::path& image);

// What RECOVERY.md says of a module: where it came from, how it is made, what each function is (C, or assembly and why) and where
// every name that is not the binary's own came from.
struct RecoveryInput {
    std::string module;                  // the original's file name
    std::uint64_t size = 0;
    std::string sha256;
    struct Unit {
        std::string name;                // as the build named it
        std::uint32_t seg = 0, off = 0;
        bool c = false;                  // rebuilt from C (else its instructions, as assembly)
        std::string reason;              // why it is assembly; of C, why it is not trusted (else empty)
    };
    std::vector<Unit> units;             // in address order
    std::map<std::string, std::string> import_of;   // build symbol of an import by number -> "MODULE.ordinal"
    std::map<std::string, std::string> sources;     // "MODULE.ordinal" / "seg:off" -> where its name is from
    std::map<std::string, std::string> headers;     // export -> the SDK header declaring it
    bool own_front = false;                         // the C was compiled by WinCompiler's own compiler (own_front.hpp)
    bool own_resources = false;                     // and the resources by CodeBreaker's
};
std::string recovery(const RecoveryInput& in, const SourceForm& form);

// ---- the parts (shared with the tests) ---------------------------------------------------------------------------------------

// `text` with every identifier that `names` maps written as its new name, and its decorated forms (`_NAME`, as C's cdecl and
// stdcall spell a symbol in an object and the assembler and linker read it) likewise.
std::string rename_identifiers(std::string_view text, const std::map<std::string, std::string>& names);
// Every identifier of a text (for telling a name that is free from one that is taken).
void identifiers_of(std::string_view text, std::set<std::string>& out);
// The renames of `wanted` that can be made: the new name a C and assembler identifier, no other identifier of the texts
// (`taken`, compared without case: the assembler's names have none), no keyword, and no two to the same name.
std::map<std::string, std::string> free_renames(const std::map<std::string, std::string>& wanted, const std::set<std::string>& taken);
// The SDK's names for the a<N> placeholders of a far Pascal function's heading in `c_text` ({a<N>: name}), where the words its
// parameters take, read last first (Pascal pushes the first argument first, so the last lies lowest -- a1), are the words the
// header's parameters take: a parameter of the heading that is one of the header's whole is given its name; two words that are
// halves of one are `<name>_off` and `<name>_seg` (a far pointer) or `<name>_lo` and `<name>_hi`. Nothing when the words do not add
// up, a type's size is not known, or the function is not __stdcall16far.
std::map<std::string, std::string> sdk_parameter_names(std::string_view c_text, std::string_view function,
                                                       const std::vector<std::pair<std::string, std::string>>& declared);
// The words (2 bytes each) a 16-bit SDK type takes on the stack: 1 or 2, or nullopt when not known.
std::optional<int> sdk_words(std::string_view type);

// The makefile's text: a rule per object (tool, options, source), the resources', and the link's.
struct Rule {
    std::string object;              // relative, with backslashes
    std::vector<std::string> needs;  // its sources
    std::string command;
};
// For wmake; `own_front`: for our nmake, and with no library folder (such a build links none of OpenWatcom's libraries).
std::string makefile(std::string_view module, const std::vector<Rule>& rules, std::string_view libpath, bool own_front = false);

}  // namespace cb::build::source_form
