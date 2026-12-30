// Makes the targets: looks at the times of the files and runs the commands.
#pragma once

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "build/nmake.hpp"
#include "makefile.hpp"

namespace cb::build::nmake {

// The commands, one after the other: cd and set hold for the ones that follow.
class Shell {
public:
    Shell(const Surroundings& surroundings, const Macros& macros, const Switches& switches) : s_(surroundings), macros_(macros), switches_(switches), folder_(surroundings.folder) {}

    struct Ended {
        int code = 0;
        std::string program;                        // as an error names it: the shell, or what was done here
    };
    Ended run(const std::string& command);
    // cd and set are done with /N too. Nothing: it is another command.
    std::optional<Ended> run_if_state(const std::string& command);
    const std::filesystem::path& folder() const { return folder_; }

private:
    std::optional<std::string> variable(std::string_view name) const;
    std::map<std::string, std::string> changed() const;
    std::optional<int> change_of_state(const std::vector<std::string>& words, const std::string& command);
    std::optional<int> own_tool(const std::string& command);
    int program(const std::string& command) const;

    const Surroundings& s_;
    const Macros& macros_;
    const Switches& switches_;
    std::filesystem::path folder_;
    std::map<std::string, std::string> set_;        // by `set`, the names in capitals
};

class Maker {
public:
    Maker(const Surroundings& surroundings, Macros& macros, Makefile& makefile);
    ~Maker();
    Maker(const Maker&) = delete;
    Maker& operator=(const Maker&) = delete;

    // One that was asked for. False: it could not be made (/K).
    bool make(const std::string& name);
    // /Q: whether something would have been made.
    bool is_something_old() const { return is_something_old_; }
    int warn(int number, const std::string& text) const;

private:
    using Time = std::filesystem::file_time_type;
    struct State {
        std::optional<Time> time;       // none: there is no such file
        bool was_made = false, has_failed = false;
    };
    struct Source {
        const Rule* rule = nullptr;
        std::string name;
    };

    State state_of(const std::string& name, int depth);
    State made(const std::string& name, Target* target, int depth);
    State made_double(const std::string& name, const Target& target, int depth);
    std::optional<Source> source_for(const std::string& name);
    std::optional<Time> time_of(const std::string& name) const;
    void show_time(const std::string& name, const std::optional<Time>& time, int depth) const;
    bool is_newer(const State& dependent, const std::optional<Time>& than) const;

    void run(const std::string& name, const std::vector<Command>& commands, const TargetMacros& macros);
    void run_one(const Command& command, std::string text, const TargetMacros& macros);
    std::string with_files(const Command& command, std::string text, const TargetMacros& macros);

    const Surroundings& s_;
    Macros& macros_;
    Makefile& makefile_;
    const Switches& on_;
    Shell shell_;
    std::map<std::string, State> done_;
    std::vector<std::string> open_;
    std::vector<std::pair<std::filesystem::path, std::string>> to_delete_;      // with the name the commands have for it
    bool is_something_old_ = false;
};

}  // namespace cb::build::nmake
