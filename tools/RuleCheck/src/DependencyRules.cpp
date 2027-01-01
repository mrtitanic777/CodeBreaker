// Rules 3, 10 and 13: dependencies point down, are declared and form no cycle; a component includes only its own
// headers and its dependencies' public headers; it has tests; only Platform knows the operating system.
#include "Rules.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <map>
#include <set>

namespace RuleCheck {
namespace {

std::string SourcePath(const ComponentModel& component, const ScannedSource& source) {
    return component.manifest.folder + "/" + source.relativePath;
}

// The component that passes on a DLL's exports (component.json's "forwards"), or null: the door into the kernel.
const ComponentModel* DoorTo(const SystemModel& model, const std::string& binary) {
    for (const ComponentModel& component : model.components) {
        if (component.manifest.forwards == binary) {
            return &component;
        }
    }
    return nullptr;
}

// Its ordinals are its own and those it passes on, so neither may use the other's.
void CheckForwards(const SystemModel& model, const ComponentModel& component, Report& report) {
    const ComponentManifest& manifest = component.manifest;
    if (manifest.forwards.empty()) {
        return;
    }
    const std::string path = manifest.folder + "/component.json";
    const ComponentModel* target = model.FindByBinary(manifest.forwards);
    const auto& declared = manifest.dependencies;
    if (manifest.kind != "dll" || target == nullptr || target->manifest.kind != "dll" ||
        std::find(declared.begin(), declared.end(), manifest.forwards) == declared.end()) {
        report.Add(4, path, 0, "'forwards' names a DLL among its dependencies, and only a DLL passes exports on");
        return;
    }
    for (const ExportEntry& own : manifest.exports) {
        for (const ExportEntry& passed : target->manifest.exports) {
            if (own.ordinal == passed.ordinal) {
                report.Add(4, path, 0, own.name + " has the ordinal of " + passed.name + ", which it passes on");
            }
        }
    }
}

// The binaries inside a program (component.json's "parts"): each is one, and no two of all their exports have one ordinal.
void CheckParts(const SystemModel& model, const ComponentModel& component, Report& report) {
    const ComponentManifest& manifest = component.manifest;
    if (manifest.parts.empty()) {
        return;
    }
    const std::string path = manifest.folder + "/component.json";
    if (manifest.kind != "exe") {
        report.Add(4, path, 0, "only a program has parts");
        return;
    }
    std::map<int, std::string> ordinals;
    const auto take = [&](const ExportEntry& entry, int first) {
        const auto [known, added] = ordinals.emplace(first + entry.ordinal, entry.name);
        if (!added) {
            report.Add(4, path, 0, entry.name + " would have the ordinal of " + known->second);
        }
    };
    for (const ExportEntry& own : manifest.exports) {
        take(own, 0);
    }
    for (const PartEntry& part : manifest.parts) {
        const ComponentModel* target = model.FindByBinary(part.of.empty() ? part.binary : part.of);
        if (target == nullptr || target == &component) {
            report.Add(3, path, 0, "has the part '" + part.binary + "', which no component builds");
            continue;
        }
        if (target->manifest.kind == "dll") {
            for (const ExportEntry& entry : target->manifest.exports) {
                take(entry, part.firstOrdinal);
            }
        }
    }
}

void CheckDeclaredDependencies(const SystemModel& model, const ComponentModel& component, Report& report) {
    const ComponentManifest& manifest = component.manifest;
    const std::string path = manifest.folder + "/component.json";
    for (const std::string& dependency : manifest.dependencies) {
        const ComponentModel* target = model.FindByBinary(dependency);
        if (target == nullptr) {
            report.Add(3, path, 0, "depends on '" + dependency + "', which no component builds");
            continue;
        }
        int own = LayerRank(manifest.layer);
        int theirs = LayerRank(target->manifest.layer);
        const ComponentModel* door = DoorTo(model, dependency);
        if (door != nullptr && door != &component && (manifest.layer == "sdk" || manifest.layer == "shell")) {
            report.Add(3, path, 0, "depends on '" + dependency + "': the SDK and the shells reach it through " +
                                       door->manifest.BinaryName());
            continue;
        }
        if (!target->manifest.forwards.empty() && theirs == own) {
            continue;  // the rest of the SDK goes through the door as the shells do
        }
        if (manifest.linked && target->manifest.linked && (theirs == own || manifest.layer == "tool")) {
            continue;  // parts of one program may use their neighbours (without a cycle: CheckCycles); a script's program, any part
        }
        if (manifest.kind == "exe" && target->manifest.linked && theirs == own) {
            continue;  // the program is made of its own layer's libraries
        }
        if (!manifest.managers.empty() && target->manifest.linked && theirs == own) {
            continue;  // the kernel holds its parts
        }
        if (manifest.linked && !target->manifest.managers.empty() && theirs == own) {
            continue;  // a library of the programs calls the kernel; one of the kernel's parts would close a cycle
        }
        if (manifest.linked && manifest.layer == "tool") {
            continue;  // a script's program may use any binary
        }
        if (manifest.layer == "tool" || theirs < 0 || theirs >= own) {
            report.Add(3, path, 0, "depends on '" + dependency + "' (layer " + target->manifest.layer +
                                       "): dependencies point only to lower layers");
        }
    }
}

// Depth-first search; a dependency met again while still on the path closes a cycle.
bool FindCycle(const SystemModel& model, const std::string& binary, std::set<std::string>& onPath,
               std::set<std::string>& done, std::vector<std::string>& cycle) {
    if (onPath.count(binary) != 0) {
        cycle.push_back(binary);
        return true;
    }
    if (done.count(binary) != 0) {
        return false;
    }
    const ComponentModel* component = model.FindByBinary(binary);
    if (component == nullptr) {
        return false;
    }
    onPath.insert(binary);
    for (const std::string& dependency : component->manifest.dependencies) {
        if (FindCycle(model, dependency, onPath, done, cycle)) {
            cycle.push_back(binary);
            return true;
        }
    }
    onPath.erase(binary);
    done.insert(binary);
    return false;
}

void CheckCycles(const SystemModel& model, Report& report) {
    std::set<std::string> done;
    for (const ComponentModel& component : model.components) {
        if (!component.manifestValid) {
            continue;
        }
        std::set<std::string> onPath;
        std::vector<std::string> cycle;
        if (FindCycle(model, component.manifest.BinaryName(), onPath, done, cycle)) {
            std::string text;
            for (auto name = cycle.rbegin(); name != cycle.rend(); ++name) {
                text += (text.empty() ? "" : " -> ") + *name;
            }
            report.Add(3, component.manifest.folder + "/component.json", 0, "dependency cycle: " + text);
            return;
        }
    }
}

// Public header name (as included: CbCore.h) -> the binary whose include/ holds it.
std::map<std::string, std::string> PublicHeaderOwners(const SystemModel& model, Report& report) {
    std::map<std::string, std::string> owners;
    for (const ComponentModel& component : model.components) {
        for (const ScannedSource& source : component.sources) {
            if (!source.IsPublicHeader()) {
                continue;
            }
            std::string name = source.relativePath.substr(std::string("include/").size());
            auto [entry, added] = owners.emplace(name, component.manifest.BinaryName());
            if (!added) {
                report.Add(3, SourcePath(component, source), 0,
                           "public header name already used by " + entry->second + ": header names are unique");
            }
        }
    }
    return owners;
}

// A header or source outside include/, as an internal component's files include it (its path under src/ or tests/) -> the
// internal component that holds it.
std::map<std::string, std::string> PrivateFileOwners(const SystemModel& model) {
    std::map<std::string, std::string> owners;
    for (const ComponentModel& component : model.components) {
        if (!component.manifest.linked) {
            continue;
        }
        for (const ScannedSource& source : component.sources) {
            std::size_t slash = source.relativePath.find('/');
            // (a name with no folder in it is found beside the file that includes it)
            if (!source.IsPublicHeader() && source.relativePath.find('/', slash + 1) != std::string::npos) {
                owners.emplace(source.relativePath.substr(slash + 1), component.manifest.BinaryName());
            }
        }
    }
    return owners;
}

// An apart folder's own "../" includes, as long as they stay inside it.
bool StaysInApartFolder(const ComponentModel& component, const ScannedSource& source, const std::string& target) {
    const std::string folder = component.ApartFolderOf(source.relativePath);
    if (folder.empty() || target.find("../") == std::string::npos) {
        return false;
    }
    const std::filesystem::path reached = (std::filesystem::path(source.relativePath).parent_path() / target).lexically_normal();
    return reached.generic_string().rfind(folder + "/", 0) == 0;
}

void CheckIncludes(const SystemModel& model, const ComponentModel& component, const std::map<std::string, std::string>& owners,
                   const std::map<std::string, std::string>& privateOwners, Report& report) {
    const ComponentManifest& manifest = component.manifest;
    const std::string own = manifest.BinaryName();
    std::set<std::string> ownFiles;
    if (manifest.linked) {
        for (const ScannedSource& source : component.sources) {
            ownFiles.insert(source.relativePath.substr(source.relativePath.find('/') + 1));
        }
    }
    for (const ScannedSource& source : component.sources) {
        for (const IncludeDirective& include : source.includes) {
            if (ownFiles.count(include.target) != 0) {
                continue;
            }
            if (StaysInApartFolder(component, source, include.target)) {
                continue;
            }
            if (include.target.find("../") != std::string::npos || include.target.find("..\\") != std::string::npos) {
                report.Add(3, SourcePath(component, source), include.line,
                           "includes '" + include.target + "' by a relative path out of its folder");
                continue;
            }
            auto hidden = privateOwners.find(include.target);
            if (manifest.linked && hidden != privateOwners.end() && owners.count(include.target) == 0) {
                report.Add(3, SourcePath(component, source), include.line,
                           "includes " + include.target + ", a private file of " + hidden->second);
                continue;
            }
            auto owner = owners.find(include.target);
            if (owner == owners.end() || owner->second == own) {
                continue;
            }
            if (manifest.linked && source.IsTest()) {
                // The parts' tests are one program, cb_tests: they may use any part that is not above their own.
                const ComponentModel* used = model.FindByBinary(owner->second);
                if (used != nullptr && LayerRank(used->manifest.layer) <= LayerRank(manifest.layer)) {
                    continue;
                }
            }
            if (std::any_of(manifest.parts.begin(), manifest.parts.end(), [&](const PartEntry& part) { return part.binary == owner->second; })) {
                continue;  // (what is inside it, it may call)
            }
            const auto& allowed = manifest.dependencies;
            const ComponentModel* door = DoorTo(model, owner->second);
            if (door != nullptr && std::find(allowed.begin(), allowed.end(), door->manifest.BinaryName()) != allowed.end()) {
                continue;  // the door's users read the headers of what it passes on
            }
            if (std::find(allowed.begin(), allowed.end(), owner->second) == allowed.end()) {
                report.Add(3, SourcePath(component, source), include.line,
                           "includes " + include.target + " of " + owner->second +
                               ", which component.json does not list as a dependency");
            }
        }
    }
}

void CheckHasTests(const ComponentModel& component, Report& report) {
    if (component.IsWhollyApart()) {
        return;
    }
    for (const ScannedSource& source : component.sources) {
        if (source.IsTest() && (source.relativePath.ends_with(".cpp") || source.relativePath.ends_with(".c"))) {
            return;
        }
    }
    report.Add(10, component.manifest.folder + "/tests", 0, "has no test source: one test binary per component");
}

// A test in a git worktree would work with another version's lists and knowledge, and judge this version by them.
void CheckTestConfiguration(const ComponentModel& component, Report& report) {
    if (component.manifest.folder == "kernel/Core.Base") {
        return;  // (has the function, its test, and base/tree_config.hpp for the others)
    }
    for (const ScannedSource& source : component.sources) {
        if (!source.IsTest()) {
            continue;
        }
        std::string text;
        for (const std::string& line : source.lines) {
            text += line + "\n";
        }
        if (!HasWord(text, "main_checkout")) {
            continue;
        }
        const std::string code = StripCode(text);  // (a linked component is read without its code lines)
        std::size_t start = 0;
        for (int number = 1; start < code.size(); ++number) {
            const std::size_t end = code.find('\n', start);
            if (HasWord(std::string_view(code).substr(start, end - start), "main_checkout")) {
                report.Add(10, SourcePath(component, source), number,
                           "reads the main checkout: a test takes its configuration from base/tree_config.hpp");
            }
            start = end + 1;
        }
    }
}

std::string Lowercase(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

bool IsOperatingSystemHeader(const std::string& target) {
    static const std::array<const char*, 11> headers = {"windows.h", "winnt.h",   "winbase.h", "unistd.h",
                                                        "dlfcn.h",   "pthread.h", "fcntl.h",   "io.h",
                                                        "direct.h",  "shlobj.h",  "winsock2.h"};
    std::string lower = Lowercase(target);
    return lower.rfind("sys/", 0) == 0 || std::find(headers.begin(), headers.end(), lower) != headers.end();
}

bool TestsPlatformMacro(const std::string& line) {
    std::size_t hash = line.find_first_not_of(" \t");
    if (hash == std::string::npos || line[hash] != '#') {
        return false;
    }
    for (const char* macro : {"_WIN32", "_WIN64", "__linux__", "__APPLE__", "__unix__", "__FreeBSD__"}) {
        if (HasWord(line, macro)) {
            return true;
        }
    }
    return false;
}

// A linked component keeps the operating-system code only it needs in folders named Windows and Posix.
bool InPlatformFolder(const std::string& path) {
    return path.find("/Windows/") != std::string::npos || path.find("/Posix/") != std::string::npos ||
           path.find("/testdata/") != std::string::npos;  // (a test's input is no code of the component)
}

void CheckPlatformCode(const ComponentModel& component, Report& report) {
    if (component.manifest.layer == "platform") {
        return;
    }
    for (const ScannedSource& source : component.sources) {
        if (component.manifest.linked &&
            (InPlatformFolder(SourcePath(component, source)) || !component.ApartFolderOf(source.relativePath).empty())) {
            continue;
        }
        for (const IncludeDirective& include : source.includes) {
            if (IsOperatingSystemHeader(include.target)) {
                report.Add(13, SourcePath(component, source), include.line,
                           "includes " + include.target + ": only Platform includes operating-system headers");
            }
        }
        for (std::size_t i = 0; i < source.lines.size(); ++i) {
            if (TestsPlatformMacro(source.lines[i])) {
                report.Add(13, SourcePath(component, source), static_cast<int>(i + 1),
                           "tests the operating system: platform-specific code lives only in Platform");
            }
        }
    }
}

}  // namespace

void CheckDependencies(const SystemModel& model, Report& report) {
    std::map<std::string, std::string> owners = PublicHeaderOwners(model, report);
    std::map<std::string, std::string> privateOwners = PrivateFileOwners(model);
    for (const ComponentModel& component : model.components) {
        if (component.manifestValid) {
            CheckDeclaredDependencies(model, component, report);
            CheckForwards(model, component, report);
            CheckParts(model, component, report);
            CheckIncludes(model, component, owners, privateOwners, report);
        }
        CheckHasTests(component, report);
        CheckTestConfiguration(component, report);
        CheckPlatformCode(component, report);
    }
    CheckCycles(model, report);
}

}  // namespace RuleCheck
