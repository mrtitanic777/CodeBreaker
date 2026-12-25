// files/files.hpp -- opening a person's file through the kernel (Core.dll, through CodeBreaker.dll) and the format drivers beside the program.
//
//     files::describe(path)                       what the file is and holds, by the driver that claims it
//     for (files::Volume& v : files::volumes(path))   every volume of files in it: a disc, a disk, a cabinet, an archive
//         for (const files::Entry& e : v.files()) Bytes data = v.read(e);
//     files::extract(path, folder, {"*.dll"})     write its files out
//
// The kernel is loaded at the first call and stays loaded. Any thread may call.
#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/bytes.hpp"
#include "formats/inspect.hpp"

namespace cb::files {

// The names of the loaded drivers ("Formats.Windows.dll"), in name order; empty when the kernel is not beside the program.
std::vector<std::string> drivers();

// Everything known about the file at `path`; never throws. A file that a driver CodeBreaker does not ship claims is described by what
// that driver answers, every other by formats::inspect::describe. `hooks` as there.
formats::inspect::Description describe(const std::filesystem::path& path, const formats::inspect::DescribeHooks& hooks = {});
// The same of a file that is in memory; `name` is its file name.
formats::inspect::Description describe(Bytes data, std::string_view name);

// One file or folder of a volume.
struct Entry {
    std::string path;      // folders separated by '/'
    std::uint64_t size = 0;
    bool is_dir = false;
    std::string when;      // "YYYY-MM-DD HH:MM", empty when the volume does not say
    std::uint32_t index = 0;   // its place among the driver's entries
};

// An open volume; it is closed with the object.
class Volume {
public:
    Volume(Volume&&) noexcept;
    Volume& operator=(Volume&&) noexcept;
    ~Volume();

    const std::string& kind() const;     // "iso9660", "fat16", "cab", "zip", ...
    const std::string& label() const;
    const std::string& where() const;    // where in the file it is, empty for the whole file
    const std::string& driver() const;   // the driver that reads it
    // Every file and folder, folders before what is in them.
    const std::vector<Entry>& files() const;
    // The contents of a file (empty for a folder). IoError when they cannot be read.
    Bytes read(const Entry& entry) const;

private:
    struct State;
    explicit Volume(std::unique_ptr<State> state);
    std::unique_ptr<State> state_;
    friend std::vector<Volume> volumes(const std::filesystem::path& file);
};

// Every volume in a file. NotFoundError when the file or the kernel is missing; FormatError when no driver claims the file.
std::vector<Volume> volumes(const std::filesystem::path& file);

// Writes the files of every volume under `folder` (each volume after the first in "volume2" ...), as formats::media::extract does.
// `names` limits it to files whose name or path matches one of the wildcards. Returns how many files were written.
std::size_t extract(const std::filesystem::path& file, const std::filesystem::path& folder, std::span<const std::string> names = {});

}  // namespace cb::files
