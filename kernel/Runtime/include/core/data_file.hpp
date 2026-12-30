// core/data_file.hpp -- the files the programs read (tables, processor descriptions, headers, the code that is compiled into converted
// programs), built into Core.dll of a download. A checkout's Core has none, and its files lie in their folders.
//
// A file asked for by its path in CodeBreaker's folder (<root>/config/tools/java.json) is found in <root>/win64/Core.dll (win32, and on Linux
// bin/Core.so) when it is not on the disk. One that is on the disk goes first. Nothing is unpacked: what these give are views of the
// program file, which is mapped into memory once and stays so. core/fs.hpp's readers ask here themselves; a program that is given a folder
// (a compiler) needs base/shipped.hpp, which unpacks it.
//
// Read by the decompiler engine too, so this header keeps to C++17.
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cb::data_file {

// The bytes of a file that is built in, whether or not it is on the disk too; valid until the process ends.
std::optional<std::string_view> find(const std::filesystem::path& file);
// Whether files under this folder are built in.
bool has_folder(const std::filesystem::path& folder);
// The files under a folder that are built in, as paths there; `deep` with those of the folders in it. Sorted.
std::vector<std::filesystem::path> files(const std::filesystem::path& folder, bool deep);
// The folders right in a folder that are built in. Sorted.
std::vector<std::filesystem::path> folders(const std::filesystem::path& folder);

// What would answer for a path: CodeBreaker's folder, the program that holds the files, and a name for them (other files, another name).
struct Source {
    std::filesystem::path root;
    std::filesystem::path file;
    std::string id;
};
std::optional<Source> source_of(const std::filesystem::path& path);

// Whether a folder is a downloaded CodeBreaker's: its Core holds the files.
bool is_root(const std::filesystem::path& folder);

// Where the program that holds the files is in a download at `root`, for this system.
std::filesystem::path carrier(const std::filesystem::path& root);

// Builds every file under `root` into a program file, each named by its path from there, as a section of its own. Returns how many they are.
std::size_t write(const std::filesystem::path& root, const std::filesystem::path& program);

}  // namespace cb::data_file
