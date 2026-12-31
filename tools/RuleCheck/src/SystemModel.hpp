// SystemModel: everything in the repository that the rules look at: each component's manifest (component.json) and
// scanned sources, and the third-party folders.
#pragma once

#include "Report.hpp"
#include "SourceScan.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace RuleCheck {

// A path as UTF-8 text. path::string() converts to the ANSI code page and throws on a name it cannot hold
// (test data named in Japanese); every path RuleCheck prints or compares goes through these.
std::string PathText(const std::filesystem::path& path);
std::string GenericPathText(const std::filesystem::path& path);


struct ExportEntry {
    std::string name;
    int ordinal = 0;  // 0 for a static library's exports, which have none
};

// A component that is linked into another program whole, as one of its parts (component.json's "parts").
struct PartEntry {
    std::string binary;    // Core.dll, Judge.exe
    int firstOrdinal = 0;  // what the program adds to the ordinals of its exports
    std::string of;        // for a program that is not a component of its own: the library that holds it
};

struct ComponentManifest {
    std::string group;   // the group folder: kernel, drivers, subsystems, sdk, shells, Tools
    std::string folder;  // from the root: kernel/Core
    std::string name;    // Core
    std::string kind;    // dll, lib, exe or tool
    std::string layer;   // platform, core, driver, subsystem, sdk, shell or tool
    std::string prefix;  // CbPlatform_; empty for a binary with managers
    // The kernel's managers (Ob, Io, Dc ...): each of its exports starts with one of them, as ntoskrnl's do.
    std::vector<std::string> managers;
    std::string description;
    std::vector<std::string> dependencies;  // binary names: Platform.dll
    std::vector<ExportEntry> exports;
    // The DLL whose exports this one passes on under their own names and ordinals (the door into the kernel); empty for the others.
    std::string forwards;
    // The one CodeBreaker.exe: the binaries that are inside it, whose exports are its own.
    std::vector<PartEntry> parts;
    std::vector<std::string> thirdParty;
    // Set when component.json has a "linked" object: a library linked into the program, whose interface is its C++
    // headers (RULES.md, "Linked components"). It is held to every rule but those of a binary's C interface.
    bool linked = false;
    // Its "apart" folders, from the component: code kept as its origin or its use has it (an engine taken from another
    // project, a library built into the programs CodeBreaker makes). Not held to rule 13; "../" stays inside the folder.
    std::vector<std::string> apart;

    // The file the component builds: Core.dll, CodeBreaker.lib, CodeBreaker.exe; a tool builds <name>.exe.
    std::string BinaryName() const;
};

struct ComponentModel {
    ComponentManifest manifest;
    bool manifestValid = false;
    // Every source under include/, src/ and tests/. Of a linked component's only the lines and #includes are read
    // (no rule asks for its functions or types).
    std::vector<ScannedSource> sources;

    // The apart folder that holds a file (its path in the component), or empty.
    std::string ApartFolderOf(const std::string& relativePath) const;
    // True when every source under src/ is in an apart folder.
    bool IsWhollyApart() const;
};

struct SystemModel {
    std::filesystem::path root;  // the repository root
    std::vector<ComponentModel> components;
    std::vector<std::string> thirdParty;  // folder names under thirdparty/

    const ComponentModel* FindByBinary(const std::string& binaryName) const;
};

// The groups, and the layers each one may hold.
const std::vector<std::string>& GroupNames();
// The end-to-end tests' data: the one folder of tools/ that is not a component.
inline constexpr const char* ToolTestsFolder = "tools/tests";

bool GroupAllowsLayer(const std::string& group, const std::string& layer);

// The rank of a layer, lowest first (platform 0 ... shell 4); -1 for a tool or an unknown layer.
int LayerRank(const std::string& layer);

// True when an internal component may be of `kind` in `layer`: lib in any layer, else the layer's own kind.
bool InternalKindAllowed(const std::string& kind, const std::string& layer);

// The kind a layer's components build: dll, lib, exe or tool.
std::string KindOfLayer(const std::string& layer);

// Loads the repository from `root`; problems reading a component.json are reported as rule 2 violations.
SystemModel LoadSystem(const std::filesystem::path& root, Report& report);

// Reads a whole file; returns false when it cannot be read.
bool ReadTextFile(const std::filesystem::path& path, std::string& text);

}  // namespace RuleCheck
