// knowledge/header_folders.hpp -- the folders the prototypes are read from (the readers of them are symbols/prototypes).
//
// A base remembers its header folders, and says nothing of what is read from them: it is the layer above that reads
// the headers and keeps the declarations in the base (symbols/knowledge_tables).
#pragma once

#include <filesystem>
#include <vector>

namespace cb::knowledge {

// The header folders, the compiler's first (it is the one whose declarations are kept), then Microsoft's.
struct HeaderFolders {
    std::vector<std::filesystem::path> w32;
    std::vector<std::filesystem::path> w16;
    std::vector<std::filesystem::path> w64;

    // The folders of OpenWatcom (`openwatcom_root`, may be empty) and of the period SDK and DDK (`reference_root`)
    // that exist, and the newest Windows SDK's um and shared folders when one is installed (w64). Where OpenWatcom is not
    // installed its place is taken by what CodeBreaker carries of its headers (`shipped(checkout_root)`): the names, constants
    // and structures of Windows are the same on every computer.
    static HeaderFolders standard(const std::filesystem::path& openwatcom_root, const std::filesystem::path& reference_root,
                                  const std::filesystem::path& checkout_root);
    // config/knowledge/windows/openwatcom of CodeBreaker's folder: `nt` and `win`.
    static std::filesystem::path shipped(const std::filesystem::path& checkout_root);
};

// The newest Windows SDK's include folders on this computer (`<kit>/Include/<version>/um` and `shared`): the WindowsSdkDir
// environment's kit, else the standard place; empty when none is installed.
std::vector<std::filesystem::path> windows_sdk_include();

}  // namespace cb::knowledge
