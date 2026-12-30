// knowledge/header_folders.hpp -- the folders the prototypes are read from (the readers of them are symbols/prototypes).
//
// A base remembers its header folders, and says nothing of what is read from them: it is the layer above that reads
// the headers and keeps the declarations in the base (symbols/knowledge_tables).
#pragma once

#include <filesystem>
#include <vector>

namespace cb::knowledge {

// What Windows declares: the list CodeBreaker carries first (its declarations are the ones kept), then the folders of headers.
struct HeaderFolders {
    std::filesystem::path declarations;   // the folder of the list (symbols/windows_declarations), or empty
    std::vector<std::filesystem::path> w32;
    std::vector<std::filesystem::path> w16;
    std::vector<std::filesystem::path> w64;

    // CodeBreaker's list, the folders of the period SDK and DDK (`reference_root`, may be empty) that exist, and the newest
    // Windows SDK's um and shared folders when one is installed (w64). The names, constants and structures of Windows are the
    // same on every computer.
    static HeaderFolders standard(const std::filesystem::path& reference_root, const std::filesystem::path& checkout_root);
    // config/knowledge/windows/declarations of CodeBreaker's folder.
    static std::filesystem::path shipped(const std::filesystem::path& checkout_root);
};

// The newest Windows SDK's include folders on this computer (`<kit>/Include/<version>/um` and `shared`): the WindowsSdkDir
// environment's kit, else the standard place; empty when none is installed.
std::vector<std::filesystem::path> windows_sdk_include();

}  // namespace cb::knowledge
