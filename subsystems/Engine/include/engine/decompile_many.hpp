// engine/decompile_many.hpp -- many programs decompiled in one go: `codebreaker decompile <module|folder>... --out FOLDER`.
//
// Starting costs more than a small program does: the tables, the processor descriptions and the knowledge base are read before the first function.
// Here copies of this program (jobs/workers.hpp) read them once and take one program after the other, the largest first, as many at once as the
// computer has processors and memory for. One that crashes takes the program it was at with it and nothing else: a new one goes on. The same file in
// two folders is decompiled once. Each program's source is what decompiling it alone gives.
#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/config.hpp"
#include "jobs/workers.hpp"

namespace cb::engine::decompile_many {

struct Item {
    std::filesystem::path program;
    std::optional<std::filesystem::path> out;   // where its source goes (.c; .cpp for a C++ program); without one, its own project folder
};

// The programs in a folder and those below it, by path: files CodeBreaker's decompiler reads.
std::vector<std::filesystem::path> programs_in(const std::filesystem::path& folder);

// Each program with its place below `out`: as its folders are below the one that holds them all ("WINDOWS/notepad.exe" -> "WINDOWS/notepad.exe.c").
std::vector<Item> placed(const std::vector<std::filesystem::path>& programs, const std::optional<std::filesystem::path>& out);

struct Options {
    bool by_class = false;
    int at_once = 0;   // how many programs side by side; 0: what the computer carries
    std::vector<std::string> new_modules;   // the hashes of those the knowledge base has not seen: they lend each other no names (CB_NAMES_NOT_FROM)
};

struct Summary {
    std::size_t done = 0, failed = 0;
    std::size_t copies = 0;   // of those done: the same file as another
};

// The hashes of the programs `known` says no to, for Options::new_modules.
std::vector<std::string> new_among(const std::vector<Item>& items, const std::function<std::optional<std::string>(const std::filesystem::path&)>& hash_of,
                                   const std::function<bool(const std::string&)>& known);

// Decompiles them all. `say` is given a line for each as it is finished.
Summary run(const config::Config& config, const jobs::WorkerLauncher& launcher, const std::vector<Item>& items, const Options& options,
            const std::function<void(std::string_view)>& say);

// What the copies of this program are started for.
void register_worker_kind(jobs::WorkerKinds& kinds);

}  // namespace cb::engine::decompile_many
