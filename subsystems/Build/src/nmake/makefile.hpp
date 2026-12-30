// What a makefile says: its targets, its rules for file name extensions and its switches. The macros are in Macros.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "macros.hpp"

namespace cb::build::nmake {

struct InlineFile {
    std::string name;               // empty: one of a name of our own
    std::string text;
    bool is_kept = false;
};

struct Command {
    std::string text;               // with the marks in front of it; the target's own macros are not worked out yet
    std::vector<InlineFile> files;  // one for each << in it
};

// One description: `targets : dependents` and the commands below it.
struct Block {
    std::vector<std::string> dependents;
    std::vector<Command> commands;
};

struct Target {
    std::string name;               // as the makefile has it
    bool is_double = false;         // `::`: each block is for itself
    std::vector<Block> blocks;
};

// {from}.c{to}.obj:
struct Rule {
    std::string from_folder, from, to_folder, to;
    std::vector<Command> commands;
};

struct Switches {
    bool all = false, equal_too = false, no_messages = false, shows_times = false, environment_first = false, ignores_errors = false, goes_on = false, only_shows = false, no_logo = false,
         prints = false, only_asks = false, no_rules = false, is_silent = false, only_touches = false;
    // The switch of a letter; nullptr: there is none.
    bool* of(char letter);
    std::string letters() const;    // $(MAKEFLAGS)
};

struct Makefile {
    std::vector<Target> targets;
    std::vector<std::string> first;                 // the targets of the first description: made when none is asked for
    std::map<std::string, std::size_t> by_name;     // its key (key_of) to its place in `targets`
    std::vector<Rule> rules;                        // the later ones go first
    std::vector<std::string> suffixes;              // of .SUFFIXES
    std::set<std::string> precious;
    Switches switches;

    Target* find(const std::string& name);
};

// The same file has the same key: small letters where the system does not tell them apart, one kind of slash, no ".\".
std::string key_of(const std::string& name);
std::filesystem::path path_of(const std::filesystem::path& folder, const std::string& name);
// The path as commands and messages have it, with the system's own slashes.
std::string written(const std::filesystem::path& path);
// Without the quotes around it.
std::string plain(const std::string& name);

struct Reading {
    Macros& macros;
    Makefile& into;
    std::filesystem::path folder;                                   // the one NMAKE runs in
    std::string include;                                            // folders for !INCLUDE
    std::function<int(const std::string& command)> exit_code;       // for !IF [command]
    std::function<void(const std::string& text)> say;               // !MESSAGE
    std::function<void(int number, const std::string& text)> warn;
};

// `name` is what the messages call the file.
void read_makefile(const Reading& reading, const std::string& name, const std::string& text);
void add_predefined_rules(const Reading& reading);

// The files `name` stands for: * and ? worked out, {folder;folder}name found. What there is not stays as it is.
std::vector<std::string> files_of(const std::filesystem::path& folder, const std::string& name);

}  // namespace cb::build::nmake
