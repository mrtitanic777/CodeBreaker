// base/shipped.hpp -- CodeBreaker's own files for programs that must have them on the disk: compilers, cmake, Java, .NET.
//
// A download has its files in Core.dll (core/data_file.hpp), and CodeBreaker reads them there. A compiler cannot: what it needs is
// unpacked into the state folder the first time something is converted that needs it, a part at a time (the Xbox 360 runtime with its
// headers is one), and put right again when CodeBreaker has been updated. In a checkout every file is where it belongs and nothing is copied.
#pragma once

#include <filesystem>

namespace cb::shipped {

// Where on the disk the file or folder is that CodeBreaker's folder has as `path` (<root>/config/xna/runtime): `path` itself in a checkout,
// else its unpacked copy. A path no data file has comes back as it is.
std::filesystem::path on_disk(const std::filesystem::path& path);
// ... with the state folder named, not the running CodeBreaker's.
std::filesystem::path on_disk(const std::filesystem::path& path, const std::filesystem::path& state);

// The folder that stands for CodeBreaker's own to a converted Xbox 360 game's build: <that>/thirdparty/Bundled is there, and the runtime.
std::filesystem::path xbox360_root(const std::filesystem::path& root, const std::filesystem::path& state);

}  // namespace cb::shipped
