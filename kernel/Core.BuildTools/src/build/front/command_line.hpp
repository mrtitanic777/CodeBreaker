// The command line of Microsoft's cl.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "build/front/listing.hpp"
#include "build/front/module.hpp"
#include "build/front/target.hpp"

namespace cb::build::front {

struct CommandLine {
    struct Source {
        std::string path;
        Language language = Language::C;
        bool is_assembly = false;               // 16 bits: for MASM
    };
    enum class Action : std::uint8_t {
        Compile,
        Preprocess,         // /E, /EP: to the screen
        PreprocessToFile,   // /P: NAME.i
        CheckOnly,          // /Zs
    };

    // What is linked, in the order it was written: a source's object file, or a file that is one already.
    struct Piece {
        std::string path;
        std::optional<std::size_t> source;      // its place in `sources`
    };
    // What cl 1.52c hands on to MASM (assembly_call.hpp), beside /I, /Zi and /Zd.
    struct Assembly {
        std::vector<std::string> definitions;   // /D as it was written
        std::vector<std::string> arguments;     // /MA
        std::optional<std::string> listing;     // /Fs, which is for sources of C, too; empty or a folder: the source's name
    };
    // /Fa, /Fc, /Fl and, of 32 bits, /FA with `c` and `s`: what was made, as an assembler's source.
    struct CodeListing {
        ListingForm form;
        std::string path;                       // empty or a folder: the source's name
        std::string ending;                     // .asm, .cod; of a path without one, too
    };
    // What cl hands on to the linker.
    struct Link {
        std::vector<Piece> pieces;
        std::vector<std::string> libraries;     // NAME.lib
        std::vector<std::string> system_libraries;      // 16 bits, /GA, /GD, /L: the C library for Windows in the place of ...
        std::string without_library;            // ... this one, which the objects ask for
        std::string definitions, resources;     // NAME.def, NAME.res
        std::string program;                    // /Fe
        std::optional<std::string> map;         // /Fm; empty: the program's name
        std::uint32_t stack = 0;                // /F
        bool is_library = false;                // /LD
        std::vector<std::string> arguments;     // behind /link
        bool is_called_itself = false;          // LINK without cl (link_line.hpp): in 16 bits it takes no notice of case unless told to
    };

    Target target;                              // (its language is the source's)
    std::vector<Source> sources;
    bool only_compiles = false;                 // /c
    bool has_nothing_to_do = false;             // /c, and all files are for the linker
    Link link;
    Assembly assembly;
    std::optional<CodeListing> code_listing;
    Action action = Action::Compile;
    bool with_lines = true;                     // /EP: without #line
    std::string object;                         // /Fo; ends in \ or /: a folder
    std::string preprocessed;                   // /Fi
    std::optional<std::string> browser_file;    // /FR, /Fr; empty or a folder: the source's name
    std::vector<std::string> include_folders;   // /I, then those of INCLUDE
    bool no_standard_folders = false;           // /X
    bool no_predefined = false;                 // /u: none of the compiler's own macros
    bool names_never_set = false;               // /NV, no switch of Microsoft's: only read, and say which variables nothing gives a value (never_set.hpp)
    std::vector<std::string> definitions;       // /D as `NAME=text`, /U as `!NAME`, in their order
    std::vector<std::string> forced_includes;   // /FI
    int warning_level = 1;
    bool warnings_are_errors = false;           // /WX
    bool line_numbers = false;                  // /Zd, /Zi, /Z7
    bool symbols = false;                       // /Zi, /Z7
    ModuleOptions module;                       // (its source is filled in for each)
    std::vector<std::string> said;              // what cl says of the command line itself

    // `read` reads the files of @NAME. `before`: what the variable CL says, as if it stood first.
    static CommandLine parse(const std::vector<std::string>& arguments, Machine machine, const std::function<std::optional<std::string>(const std::string&)>& read, std::string_view before = {});

    std::string object_of(const Source& source) const;
    // The listings' files. (In 16 bits a name that was given is for the first of several sources.)
    std::string code_listing_of(const Source& source) const;
    std::string source_listing_of(const Source& source) const;
    std::string browser_file_of(const Source& source) const;

private:
    std::string listing_of(const Source& source, const std::string& path, const std::string& ending) const;
};

// Names of files: its ending, with the dot; and the name alone, without folder and ending.
std::string_view extension(std::string_view path);
std::string base_name(std::string_view path);
std::string lower_case(std::string_view s);

}  // namespace cb::build::front
