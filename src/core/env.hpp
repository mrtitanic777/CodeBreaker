// core/env.hpp -- the environment variables CodeBreaker reads: one table, one way to read them.
//
// Every variable the program, its tests or its helper programs read is a row of the table in env.cpp: its name, its type, whether it
// changes results, and what it means. `codebreaker help env` prints the table; docs/reference/environment.md is the same table
// in a page. Code never reads the environment itself (no getenv, no fs::get_env): it asks this header, and a name that is not in the
// table stops the program with a message (so a new variable cannot be read without being described). env_test.cpp scans src/ and
// fails on a name that is read and not listed, and on a row that nothing reads.
//
// The one rule for on/off switches (a Kind::flag variable, read with flag()):
//   - not set, or set to an empty value  -> the switch's default (each reader says it: most are off, a few are on);
//   - set to 0, false, no, off or none (any case, spaces around ignored) -> off;
//   - set to anything else (1, true, yes, on, a path, ...) -> on.
// An empty value counts as not set for every kind, so `set CB_X=` clears a variable on every platform.
#pragma once

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cb::env {

// What the value is.
enum class Kind {
    flag,     // on/off, read by the one rule above
    number,   // a whole number (or a decimal one, where the row says so)
    path,     // a file or folder
    text,     // free text (a name, a mode, a filter, a command line)
    list,     // several items separated by the platform's path separator (';' on Windows, ':' elsewhere)
};

// What the variable changes. Only `results` changes what CodeBreaker produces or decides; the rest are about where things are, how fast,
// what is logged, what tests do, or the operating system's own variables.
enum class Effect {
    results,       // changes the output or a verdict: set it the same way when you compare two runs
    where,         // names a tool, a folder or a file CodeBreaker would otherwise look for itself (results change only if it names a different tool)
    speed,         // changes speed, memory, parallelism or caching, not the output
    diagnostics,   // logging, traces, dumps, kept scratch files: more output, same results
    test,          // read only by tests and test harnesses (opt-in proofs, golden updates, sample folders)
    system,        // the operating system's or another tool's own variable, read to find things
};

struct Variable {
    std::string_view name;      // exactly as spelled; a name ending in '*' is a family (CB_KIT_*: any name after the prefix)
    Kind kind;
    Effect effect;
    std::string_view meaning;   // one line, plain words
    // Where it is read: "program" (codebreaker.exe and the libraries), "runtime" (the Xbox 360 game runtime and the programs written for
    // it), "engine" (the decompiler engine), "tool" (a helper program), "output" (read by programs CodeBreaker writes), "tests".
    std::string_view reader = "program";
};

// The whole table, results-changing rows first, then by effect, then by name.
std::span<const Variable> variables();

// The row for `name`, or nullptr. A family row such as CB_KIT_* matches every name that starts with its prefix, except the CB_<SETTING> row, which
// is reached only through family().
const Variable* find(std::string_view name);

std::string_view kind_name(Kind kind);
std::string_view effect_name(Effect effect);

// ---- reading ----------------------------------------------------------------------------------------------------------------------
// Every reader below stops the program with a message when `name` is not in the table.

// The raw value, or nullopt when the variable is not set or is empty.
std::optional<std::string> get(std::string_view name);

// Whether the variable is set to a non-empty value (the value itself may be 0 or "no": see flag() for on/off).
bool is_set(std::string_view name);

// The on/off rule at the top of this file. `fallback` is the default, used when the variable is not set (or empty).
bool flag(std::string_view name, bool fallback = false);

// The value, or `fallback` when not set.
std::string text(std::string_view name, std::string_view fallback = {});

// The value as a path, nullopt when not set. Surrounding quotes and spaces are removed.
std::optional<std::filesystem::path> path(std::string_view name);

// The value as a whole number, nullopt when not set or not a number.
std::optional<long long> number(std::string_view name);

// The value as a decimal number, nullopt when not set or not a number.
std::optional<double> decimal(std::string_view name);

// The items of a Kind::list variable (empty items dropped).
std::vector<std::string> list(std::string_view name);

// The value of the variable `prefix + name` of a family row (CB_KIT_<NAME>, CB_<SETTING>): nullopt when not set. `prefix` + '*' must be
// a family row, or the program stops.
std::optional<std::string> family(std::string_view prefix, std::string_view name);

// The value of any variable, for a program CodeBreaker runs in the place of another (the Open Watcom compiler reads INCLUDE, WCC and what a
// directive file names; a script reads %!NAME): the name is the tool's, not CodeBreaker's, so it is not checked against the table.
std::optional<std::string> inherited(std::string_view name);

// The rule of flag() for a value already in hand (a setting that arrived another way than the environment).
bool is_on(std::string_view value);
bool is_off(std::string_view value);

// ---- the help ---------------------------------------------------------------------------------------------------------------------

// The table as `codebreaker help env` prints it: grouped by what the variable changes, results-changing first.
std::string help_text();

// The table as the page docs/reference/environment.md (markdown).
std::string reference_page();

}  // namespace cb::env
