// The command line of Microsoft's cl.
#pragma once

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "build/front/module.hpp"
#include "build/front/target.hpp"

namespace cb::build::front {

struct CommandLine {
    struct Source {
        std::string path;
        Language language = Language::C;
    };
    enum class Action : std::uint8_t {
        Compile,
        Preprocess,         // /E, /EP: to the screen
        PreprocessToFile,   // /P: NAME.i
        CheckOnly,          // /Zs
    };

    Target target;                              // (its language is the source's)
    std::vector<Source> sources;
    Action action = Action::Compile;
    bool with_lines = true;                     // /EP: without #line
    std::string object;                         // /Fo; ends in \ or /: a folder
    std::string preprocessed;                   // /Fi
    std::vector<std::string> include_folders;   // /I, then those of INCLUDE
    bool no_standard_folders = false;           // /X
    std::vector<std::string> definitions;       // /D as `NAME=text`, /U as `!NAME`, in their order
    std::vector<std::string> forced_includes;   // /FI
    int warning_level = 1;
    bool warnings_are_errors = false;           // /WX
    bool line_numbers = false;                  // /Zd, /Zi, /Z7
    bool symbols = false;                       // /Zi, /Z7
    ModuleOptions module;                       // (its source is filled in for each)
    std::vector<std::string> linker_arguments;  // behind /link
    std::vector<std::string> said;              // what cl says of the command line itself

    // `read` reads the files of @NAME.
    static CommandLine parse(const std::vector<std::string>& arguments, Machine machine, const std::function<std::optional<std::string>(const std::string&)>& read);

    std::string object_of(const Source& source) const;
};

}  // namespace cb::build::front
