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

struct ComponentManifest {
    std::string group;   // the group folder: Kernel, Drivers, Subsystems, Sdk, Shells, Tools
    std::string folder;  // from the root: Kernel/Core
    std::string name;    // Core
    std::string kind;    // dll, lib, exe or tool
    std::string layer;   // platform, core, driver, subsystem, sdk, shell or tool
    std::string prefix;  // CbCore_
    std::string description;
    std::vector<std::string> dependencies;  // binary names: Platform.dll
    std::vector<ExportEntry> exports;
    std::vector<std::string> thirdParty;
    // Set when component.json has a "migrated" object: old CodeBreaker code moved in as it was (RULES.md,
    // "Migrated components"). `migratedFrom` is the list of old src/ folders the component holds.
    bool migrated = false;
    std::vector<std::string> migratedFrom;
    // Set when component.json has a "linked" object: a library linked into the program, whose interface is its C++
    // headers (RULES.md, "Linked components"). It is held to every rule but those of a binary's C interface.
    bool linked = false;

    // Part of the program, not a binary of its own with a C interface: migrated or linked.
    bool IsInternal() const { return migrated || linked; }

    // The file the component builds: Core.dll, CodeBreaker.lib, CodeBreaker.exe; a tool builds <name>.exe.
    std::string BinaryName() const;
};

struct ComponentModel {
    ComponentManifest manifest;
    bool manifestValid = false;
    // Every source under include/, src/ and tests/. Of an internal component's only the lines and #includes are read
    // (no rule asks for its functions or types), and of a migrated one's only the #includes are kept.
    std::vector<ScannedSource> sources;
};

struct SystemModel {
    std::filesystem::path root;  // the repository root
    std::vector<ComponentModel> components;
    std::vector<std::string> thirdParty;  // folder names under ThirdParty/

    const ComponentModel* FindByBinary(const std::string& binaryName) const;
};

// The groups, and the layers each one may hold.
const std::vector<std::string>& GroupNames();
bool GroupAllowsLayer(const std::string& group, const std::string& layer);

// The rank of a layer, lowest first (platform 0 ... shell 4); -1 for a tool or an unknown layer.
int LayerRank(const std::string& layer);

// True when an internal component may be of `kind` in `layer`: lib in any layer, else the layer's own kind.
bool InternalKindAllowed(const std::string& kind, const std::string& layer);

// The kind a layer's components build: dll, lib, exe or tool.
std::string KindOfLayer(const std::string& layer);

// Loads the repository from `root`; problems reading a component.json are reported as rule 2 violations.
// With `migratedAsLinked`, a migrated component is loaded as a linked one, to see what it still has to do.
SystemModel LoadSystem(const std::filesystem::path& root, Report& report, bool migratedAsLinked = false);

// Reads a whole file; returns false when it cannot be read.
bool ReadTextFile(const std::filesystem::path& path, std::string& text);

}  // namespace RuleCheck
