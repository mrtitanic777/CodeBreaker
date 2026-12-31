// Rules 4, 7, 8 and 11: public headers are C; exports carry their component's prefix, are declared, unique, at
// registered ordinals and tested; status codes and object types each live in their one registry.
#include "Rules.hpp"

#include <cctype>
#include <map>
#include <set>

namespace RuleCheck {
namespace {

const char* const StatusRegistry = "kernel/Platform/include/CbStatus.h";
const char* const ObjectTypeRegistry = "kernel/Core/include/CbObjectTypes.h";

std::string SourcePath(const ComponentModel& component, const ScannedSource& source) {
    return component.manifest.folder + "/" + source.relativePath;
}

void CheckPublicHeaderIsC(const ComponentModel& component, const ScannedSource& source, Report& report) {
    for (const IncludeDirective& include : source.includes) {
        if (!include.target.ends_with(".h")) {
            report.Add(4, SourcePath(component, source), include.line,
                       "a public header includes only C headers (.h), not " + include.target);
        }
    }
    for (std::size_t i = 0; i < source.codeLines.size(); ++i) {
        const std::string& line = source.codeLines[i];
        for (const char* word : {"namespace", "template", "class", "throw", "try"}) {
            if (HasWord(line, word)) {
                report.Add(4, SourcePath(component, source), static_cast<int>(i + 1),
                           std::string("'") + word + "' in a public header: the ABI between binaries is C");
            }
        }
        if (line.find("std::") != std::string::npos) {
            report.Add(4, SourcePath(component, source), static_cast<int>(i + 1),
                       "'std::' in a public header: no C++ type crosses a binary boundary");
        }
    }
}

void CheckOrdinals(const ComponentModel& component, Report& report) {
    const ComponentManifest& manifest = component.manifest;
    const std::string path = manifest.folder + "/component.json";
    if ((manifest.kind == "exe" || manifest.kind == "tool") && manifest.parts.empty() && !manifest.exports.empty()) {
        report.Add(4, path, 0, "an executable exports nothing");
    }
    std::set<int> ordinals;
    for (const ExportEntry& entry : manifest.exports) {
        if (manifest.kind == "dll" && (entry.ordinal <= 0 || !ordinals.insert(entry.ordinal).second)) {
            report.Add(4, path, 0, entry.name + ": a DLL export needs its own positive ordinal");
        }
        if (manifest.kind == "lib" && entry.ordinal != 0) {
            report.Add(4, path, 0, entry.name + ": a static library's exports have no ordinals");
        }
    }
}

bool DeclaredInPublicHeader(const ComponentModel& component, const std::string& name) {
    for (const ScannedSource& source : component.sources) {
        if (source.IsPublicHeader() && source.CodeHasWord(name)) {
            return true;
        }
    }
    return false;
}

bool UsedByTests(const ComponentModel& component, const std::string& name) {
    for (const ScannedSource& source : component.sources) {
        if (source.IsTest() && source.CodeHasWord(name)) {
            return true;
        }
    }
    return false;
}

// Whether an export starts with its component's prefix or, in a binary with managers, with one of them: ObOpenObject.
bool CarriesItsPrefix(const ComponentManifest& manifest, const std::string& name) {
    for (const std::string& manager : manifest.managers) {
        if (name.size() > manager.size() && name.rfind(manager, 0) == 0 &&
            std::isupper(static_cast<unsigned char>(name[manager.size()])) != 0) {
            return true;
        }
    }
    return !manifest.prefix.empty() && name.rfind(manifest.prefix, 0) == 0;
}

void CheckExports(const SystemModel& model, Report& report) {
    std::map<std::string, std::string> seen;  // export -> the binary that exports it
    for (const ComponentModel& component : model.components) {
        const ComponentManifest& manifest = component.manifest;
        const std::string path = manifest.folder + "/component.json";
        if (manifest.linked) {
            continue;
        }
        for (const ExportEntry& entry : manifest.exports) {
            if (!CarriesItsPrefix(manifest, entry.name)) {
                report.Add(7, path, 0, entry.name + " does not start with the prefix " + manifest.prefix + " or a manager");
            }
            if (!DeclaredInPublicHeader(component, entry.name)) {
                report.Add(7, path, 0, entry.name + " is not declared in any of its public headers");
            }
            auto [previous, added] = seen.emplace(entry.name, manifest.BinaryName());
            if (!added) {
                report.Add(7, path, 0, entry.name + " is already exported by " + previous->second);
            }
            if (!UsedByTests(component, entry.name)) {
                report.Add(11, path, 0, entry.name + " is not used by any of its tests: dead or untested");
            }
        }
    }
}

// A preprocessor line `#define <prefix>...`.
bool DefinesWithPrefix(const std::string& line, const std::string& prefix) {
    std::size_t hash = line.find_first_not_of(" \t");
    if (hash == std::string::npos || line[hash] != '#') {
        return false;
    }
    std::size_t word = line.find_first_not_of(" \t", hash + 1);
    if (word == std::string::npos || line.compare(word, 6, "define") != 0) {
        return false;
    }
    std::size_t name = line.find_first_not_of(" \t", word + 6);
    return name != std::string::npos && line.compare(name, prefix.size(), prefix) == 0;
}

// A `#define <prefix>...` anywhere but `registry` is a second registry.
void CheckRegistry(const SystemModel& model, const std::string& prefix, const std::string& registry, Report& report) {
    for (const ComponentModel& component : model.components) {
        if (component.manifest.linked) {
            continue;
        }
        for (const ScannedSource& source : component.sources) {
            if (SourcePath(component, source) == registry) {
                continue;
            }
            for (std::size_t i = 0; i < source.lines.size(); ++i) {
                if (DefinesWithPrefix(source.lines[i], prefix)) {
                    report.Add(7, SourcePath(component, source), static_cast<int>(i + 1),
                               prefix + " names are defined only in " + registry);
                }
            }
        }
    }
}

const ScannedSource* FindSource(const SystemModel& model, const std::string& path) {
    for (const ComponentModel& component : model.components) {
        for (const ScannedSource& source : component.sources) {
            if (SourcePath(component, source) == path) {
                return &source;
            }
        }
    }
    return nullptr;
}

// `#define CB_OBJECT_TYPE_X "X" /* owner: Core.dll */` -> CB_OBJECT_TYPE_X = Core.dll
std::map<std::string, std::string> ReadObjectTypeOwners(const SystemModel& model, Report& report) {
    std::map<std::string, std::string> owners;
    const ScannedSource* registry = FindSource(model, ObjectTypeRegistry);
    if (registry == nullptr) {
        return owners;
    }
    for (std::size_t i = 0; i < registry->lines.size(); ++i) {
        const std::string& line = registry->lines[i];
        if (!DefinesWithPrefix(line, "CB_OBJECT_TYPE_")) {
            continue;
        }
        std::size_t nameStart = line.find("CB_OBJECT_TYPE_");
        std::string name = line.substr(nameStart, line.find_first_of(" \t(", nameStart) - nameStart);
        std::size_t owner = line.find("owner: ");
        std::string binary = owner == std::string::npos ? "" : line.substr(owner + 7, line.find(' ', owner + 7) - owner - 7);
        if (binary.empty() || model.FindByBinary(binary) == nullptr) {
            report.Add(8, ObjectTypeRegistry, static_cast<int>(i + 1),
                       name + " needs '/* owner: <binary> */' naming a component that exists");
        }
        owners[name] = binary;
    }
    return owners;
}

void CheckObjectTypeOwners(const SystemModel& model, Report& report) {
    std::map<std::string, std::string> owners = ReadObjectTypeOwners(model, report);
    for (const ComponentModel& component : model.components) {
        if (component.manifest.linked) {
            continue;
        }
        for (const ScannedSource& source : component.sources) {
            for (std::size_t i = 0; i < source.codeLines.size(); ++i) {
                const std::string& line = source.codeLines[i];
                if (line.find("ObRegisterObjectType") == std::string::npos) {
                    continue;
                }
                for (const auto& [type, owner] : owners) {
                    if (HasWord(line, type) && owner != component.manifest.BinaryName()) {
                        report.Add(8, SourcePath(component, source), static_cast<int>(i + 1),
                                   "registers " + type + ", which " + owner + " owns");
                    }
                }
            }
        }
    }
}

}  // namespace

void CheckInterfaces(const SystemModel& model, Report& report) {
    for (const ComponentModel& component : model.components) {
        if (component.manifest.linked) {
            continue;
        }
        for (const ScannedSource& source : component.sources) {
            if (source.IsPublicHeader()) {
                CheckPublicHeaderIsC(component, source, report);
            }
        }
        if (component.manifestValid) {
            CheckOrdinals(component, report);
        }
    }
    CheckExports(model, report);
    CheckRegistry(model, "CB_STATUS_", StatusRegistry, report);
    CheckRegistry(model, "CB_OBJECT_TYPE_", ObjectTypeRegistry, report);
    CheckObjectTypeOwners(model, report);
}

}  // namespace RuleCheck
