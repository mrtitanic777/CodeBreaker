// base/part.hpp -- how a part of CodeBreaker introduces itself: the commands it has, and the files it understands.
//
// A part is a component with a file src/part.cpp. The build finds those files and makes the list of them, so the program holds no list: a new
// language or console is a new folder, and nothing in the program is changed for it. The part names itself as its folder is named, a dot written as _ :
//
//     namespace cb::parts {
//     constexpr CommandDoc kDocs[] = {{"xna", "xna <package>", "an XNA game: its C# and its content"}};
//     void introduce(Commands& commands, const Surroundings& around) { commands.set("xna", ...); }
//     extern const Part Xna;
//     const Part Xna{"Xna", kDocs, introduce};
//     }
//
// Introducing runs at every start, for every command: it must do no work. What takes any (looking for a tool, reading a file) goes in `later`.
#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "base/config.hpp"
#include "base/convert.hpp"
#include "base/corpus.hpp"
#include "core/cli.hpp"

namespace cb::parts {

// What `help` says of one command.
struct CommandDoc {
    std::string_view name;     // "decompile"
    std::string_view synopsis; // "decompile <name> [--out FILE]"
    std::string_view summary;  // "decompile any module (32-bit, 16-bit, PowerPC) to C; nothing is built"
};

// What the program gives every part. The configuration is the program's own and lives as long as it.
struct Surroundings {
    const config::Config& config;
    std::shared_ptr<base::Corpus> corpus;

    // A module of the corpus by name: its original file.
    std::function<std::optional<std::filesystem::path>(std::string_view name)> retail() const {
        return [corpus = corpus](std::string_view name) -> std::optional<std::filesystem::path> { return corpus->retail(name); };
    }
};

// Where a part hands over its commands.
class Commands {
public:
    // Runs a command from the words after its name.
    using Runner = std::function<int(std::span<const std::string> args)>;

    virtual ~Commands() = default;
    virtual void set(std::string_view name, Runner runner) = 0;
    virtual void set(cli::Command command) = 0;

    // A command that is made when it runs, with whatever it needs looked for only then.
    void later(std::string name, std::function<cli::Command()> make);
    void later_runner(std::string name, std::function<Runner()> make);
};

struct Part {
    std::string_view name;             // the component's: "Language.CSharp"
    std::span<const CommandDoc> docs;  // each command it introduces
    void (*introduce)(Commands& commands, const Surroundings& around);

    // How a file or folder is converted, when it is of a kind this part understands. `claim` is asked before the kinds the program knows itself
    // (Windows, DOS, the consoles), so it answers from the file's first bytes; `claim_last` when none of them knew the file, and may look inside
    // it. A plan for a folder follows File::target; a file's is for its original source.
    std::optional<convert::Plan> (*claim)(const convert::File& file) = nullptr;
    std::optional<convert::Plan> (*claim_last)(const convert::File& file) = nullptr;
};

}  // namespace cb::parts
