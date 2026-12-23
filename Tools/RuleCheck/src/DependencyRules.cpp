// Rules 3, 10 and 13: dependencies point down, are declared and form no cycle; a component includes only its own
// headers and its dependencies' public headers; it has tests; only Platform knows the operating system.
#include "Rules.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <map>
#include <set>

namespace RuleCheck {
namespace {

std::string SourcePath(const ComponentModel& component, const ScannedSource& source) {
    return component.manifest.folder + "/" + source.relativePath;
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
        if (manifest.IsInternal() && target->manifest.IsInternal() && (theirs == own || manifest.layer == "tool")) {
            continue;  // parts of one program may use their neighbours (without a cycle: CheckCycles); a script's program, any part
        }
        if (manifest.kind == "exe" && target->manifest.IsInternal() && theirs == own) {
            continue;  // the program is made of its own layer's libraries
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
        const ComponentModel* target = model.FindByBinary(dependency);
        if (target != nullptr && component->manifest.IsInternal() && target->manifest.IsInternal() &&
            (component->manifest.migrated || target->manifest.migrated)) {
            continue;  // a cycle among the program's parts is the migrated one's to break: it cannot be linked before
        }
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
        if (!component.manifest.IsInternal()) {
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

void CheckIncludes(const SystemModel& model, const ComponentModel& component, const std::map<std::string, std::string>& owners,
                   const std::map<std::string, std::string>& privateOwners, Report& report) {
    const ComponentManifest& manifest = component.manifest;
    const std::string own = manifest.BinaryName();
    std::set<std::string> ownFiles;
    if (manifest.IsInternal()) {
        for (const ScannedSource& source : component.sources) {
            ownFiles.insert(source.relativePath.substr(source.relativePath.find('/') + 1));
        }
    }
    for (const ScannedSource& source : component.sources) {
        for (const IncludeDirective& include : source.includes) {
            if (ownFiles.count(include.target) != 0) {
                continue;
            }
            if (manifest.migrated && include.target.find("../") != std::string::npos) {
                continue;  // the old code's own paths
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
            if (manifest.IsInternal() && source.IsTest()) {
                // The parts' tests are one program, cb_tests: they may use any part that is not above their own.
                const ComponentModel* used = model.FindByBinary(owner->second);
                if (used != nullptr && LayerRank(used->manifest.layer) <= LayerRank(manifest.layer)) {
                    continue;
                }
            }
            const auto& allowed = manifest.dependencies;
            if (std::find(allowed.begin(), allowed.end(), owner->second) == allowed.end()) {
                report.Add(3, SourcePath(component, source), include.line,
                           "includes " + include.target + " of " + owner->second +
                               ", which component.json does not list as a dependency");
            }
        }
    }
}

void CheckHasTests(const ComponentModel& component, Report& report) {
    if (component.manifest.migrated) {
        return;
    }
    for (const ScannedSource& source : component.sources) {
        if (source.IsTest() && (source.relativePath.ends_with(".cpp") || source.relativePath.ends_with(".c"))) {
            return;
        }
    }
    report.Add(10, component.manifest.folder + "/tests", 0, "has no test source: one test binary per component");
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

void CheckPlatformCode(const ComponentModel& component, Report& report) {
    if (component.manifest.layer == "platform" || component.manifest.migrated) {
        return;
    }
    for (const ScannedSource& source : component.sources) {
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
            CheckIncludes(model, component, owners, privateOwners, report);
        }
        CheckHasTests(component, report);
        CheckPlatformCode(component, report);
    }
    CheckCycles(model, report);
}

}  // namespace RuleCheck
