// Rules 1, 2, 6 and 12: one folder per binary with the same shape, no catch-all folders, file names of full words,
// one class per file, and third-party code in its own folder with its license and version.
#include "Rules.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <string_view>

namespace RuleCheck {
namespace fs = std::filesystem;

namespace {

std::string Lowercase(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

bool IsCatchAllName(const std::string& folderName) {
    static const std::array<const char*, 9> names = {"util",   "utils", "common",  "misc",   "helpers",
                                                     "helper", "shared", "stuff", "general"};
    std::string lower = Lowercase(folderName);
    return std::find(names.begin(), names.end(), lower) != names.end();
}

// Root folders that are not groups: build output, third-party code, the build's CMake, the docs, the migration
// script and its map, and the old CodeBreaker's data (config, samples), which keep their names.
bool IsPlainRootFolder(const std::string& name) {
    static const std::array<const char*, 11> names = {"build", "thirdparty", "cmake",  "docs",
                                                      "config", "samples", "work",
                                                      "toolchains", "test-inputs", "keys", "Converted"};
    return std::find(names.begin(), names.end(), name) != names.end();
}

// The old CodeBreaker's data and the migration script are not code: their folder names (config/.../java/util) stay.
bool IsDataRootFolder(const std::string& name) {
    return name == "config" || name == "samples" || name == "work" ||
           name == "toolchains" || name == "test-inputs" || name == "keys" || name == "Converted";
}

// An apart folder of a linked component (component.json): it keeps the folder names it came with.
bool IsApartFolder(const SystemModel& model, const fs::path& folder) {
    for (const ComponentModel& component : model.components) {
        for (const std::string& apart : component.manifest.apart) {
            if ((model.root / component.manifest.folder / apart).lexically_normal() == folder.lexically_normal()) {
                return true;
            }
        }
    }
    return false;
}

void CheckTopLevelFolders(const SystemModel& model, Report& report) {
    for (const fs::directory_entry& entry : fs::directory_iterator(model.root)) {
        std::string name = PathText(entry.path().filename());
        if (!entry.is_directory() || IsPlainRootFolder(name) || name[0] == '.') {
            continue;
        }
        const auto& groups = GroupNames();
        if (std::find(groups.begin(), groups.end(), name) == groups.end()) {
            report.Add(1, name, 0, "not a group folder (kernel, drivers, subsystems, sdk, shells, tools)");
        }
    }
}

void CheckCatchAllFolders(const SystemModel& model, Report& report) {
    auto iterator = fs::recursive_directory_iterator(model.root);
    for (auto entry = fs::begin(iterator); entry != fs::end(iterator); ++entry) {
        std::string name = PathText(entry->path().filename());
        if (!entry->is_directory()) {
            continue;
        }
        // (test inputs keep the names of the programs they copy: a Gradle wrapper's org/gradle/util)
        if ((name == "build" && entry.depth() == 0) || name == "thirdparty" || name[0] == '.' || name == "testdata" || name == "test_data" ||
            IsApartFolder(model, entry->path()) ||
            entry->path() == model.root / ToolTestsFolder || (entry.depth() == 0 && IsDataRootFolder(name))) {
            entry.disable_recursion_pending();
            continue;
        }
        if (IsCatchAllName(name)) {
            report.Add(1, GenericPathText(entry->path().lexically_relative(model.root)), 0,
                       "a catch-all folder name: name the folder for what it holds");
        }
    }
}

std::size_t CountOccurrences(const std::string& text, const std::string& word) {
    std::size_t count = 0;
    for (std::size_t at = text.find(word); at != std::string::npos; at = text.find(word, at + 1)) {
        std::size_t lineStart = text.rfind('\n', at);
        std::size_t hash = text.find('#', lineStart == std::string::npos ? 0 : lineStart);
        count += hash < at ? 0 : 1;  // a call after '#' on its line is a comment
    }
    return count;
}

void CheckBuildFile(const SystemModel& model, const ComponentModel& component, Report& report) {
    const std::string path = component.manifest.folder + "/CMakeLists.txt";
    std::string text;
    if (!ReadTextFile(model.root / component.manifest.folder / "CMakeLists.txt", text)) {
        report.Add(1, path, 0, "missing CMakeLists.txt");
        return;
    }
    if (CountOccurrences(text, "cb_component(") != 1) {
        report.Add(1, path, 0, "must call cb_component() exactly once");
    }
    if (CountOccurrences(text, "add_library(") + CountOccurrences(text, "add_executable(") != 0) {
        report.Add(1, path, 0, "declares its own target: a component builds one binary, through cb_component()");
    }
}

void CheckManifestValues(const ComponentModel& component, Report& report) {
    const ComponentManifest& manifest = component.manifest;
    const std::string path = manifest.folder + "/component.json";
    std::string folderName = PathText(fs::path(manifest.folder).filename());
    if (manifest.name != folderName) {
        report.Add(1, path, 0, "name '" + manifest.name + "' is not the folder's name '" + folderName + "'");
    }
    if (!GroupAllowsLayer(manifest.group, manifest.layer)) {
        report.Add(1, path, 0, "layer '" + manifest.layer + "' does not belong in " + manifest.group + "/");
    }
    // A program may be in the platform layer: one that has to run where no DLL of CodeBreaker does (Discovery.exe).
    const bool isPlatformProgram = manifest.layer == "platform" && manifest.kind == "exe" && manifest.dependencies.empty();
    if (manifest.linked ? !InternalKindAllowed(manifest.kind, manifest.layer)
                          : manifest.kind != KindOfLayer(manifest.layer) && !isPlatformProgram) {
        report.Add(2, path, 0, "kind '" + manifest.kind + "' must be '" + KindOfLayer(manifest.layer) +
                                   (manifest.linked ? "' or 'lib" : "") + "' in layer '" + manifest.layer + "'");
    }
    for (const std::string& manager : manifest.managers) {
        if (manifest.layer != "core" || manager.size() != 2 || manager[0] < 'A' || manager[0] > 'Z' || manager[1] < 'a' ||
            manager[1] > 'z') {
            report.Add(2, path, 0, "manager '" + manager + "' must look like Ob, and only the kernel has managers");
        }
    }
    bool needsPrefix = !manifest.linked && manifest.managers.empty() && (manifest.kind == "dll" || manifest.kind == "lib");
    if (needsPrefix && (manifest.prefix.size() < 4 || manifest.prefix.rfind("Cb", 0) != 0 ||
                        manifest.prefix.back() != '_')) {
        report.Add(2, path, 0, "prefix must look like CbPlatform_: 'Cb', the component, '_'");
    }
}

void CheckReadme(const SystemModel& model, const ComponentModel& component, Report& report) {
    const std::string path = component.manifest.folder + "/README.md";
    std::string text;
    if (!ReadTextFile(model.root / component.manifest.folder / "README.md", text)) {
        report.Add(2, path, 0, "missing README.md");
        return;
    }
    std::size_t lines = static_cast<std::size_t>(std::count(text.begin(), text.end(), '\n'));
    if (lines >= 60) {
        report.Add(2, path, 0, "is " + std::to_string(lines) + " lines: a README is under 60");
    }
    for (const char* heading : {"## Purpose", "## Exports", "## Dependencies"}) {
        if (text.find(heading) == std::string::npos) {
            report.Add(2, path, 0, std::string("needs a '") + heading + "' section");
        }
    }
}

void CheckComponentShape(const SystemModel& model, const ComponentModel& component, Report& report) {
    const fs::path folder = model.root / component.manifest.folder;
    // (a component that is all apart folders has only src/)
    for (const char* part : {"include", "src", "tests"}) {
        if (component.IsWhollyApart() && std::string_view(part) != "src") {
            continue;
        }
        if (!fs::is_directory(folder / part)) {
            report.Add(2, component.manifest.folder, 0, std::string("missing its ") + part + "/ folder");
        }
    }
    CheckReadme(model, component, report);
    CheckBuildFile(model, component, report);
    if (component.manifestValid) {
        CheckManifestValues(component, report);
    }
}

// PascalCase words, none of them a banned abbreviation: CodeStripper.cpp, CbCore.h.
void CheckFileName(const ComponentModel& component, const ScannedSource& source, Report& report) {
    static const std::array<const char*, 13> banned = {"Util", "Utils", "Misc", "Mgr",    "Impl",    "Tmp",  "Temp",
                                                       "Ctx",  "Cfg",   "Buf",  "Helper", "Helpers", "Stuff"};
    std::string stem = PathText(fs::path(source.relativePath).stem());
    const std::string path = component.manifest.folder + "/" + source.relativePath;
    if (stem.empty() || !std::isupper(static_cast<unsigned char>(stem[0])) ||
        !std::all_of(stem.begin(), stem.end(), [](unsigned char c) { return std::isalnum(c) != 0; })) {
        report.Add(6, path, 0, "file names are PascalCase words");
        return;
    }
    std::size_t start = 0;
    for (std::size_t i = 1; i <= stem.size(); ++i) {
        if (i == stem.size() || std::isupper(static_cast<unsigned char>(stem[i]))) {
            std::string word = stem.substr(start, i - start);
            if (std::find(banned.begin(), banned.end(), word) != banned.end()) {
                report.Add(6, path, 0, "'" + word + "' is an abbreviation or a catch-all: use the full word");
            }
            start = i;
        }
    }
}

void CheckOneClassPerFile(const ComponentModel& component, const ScannedSource& source, Report& report) {
    int classes = 0;
    for (const TypeDefinition& type : source.types) {
        if (type.isClass && !type.isDetail && ++classes == 2) {
            report.Add(6, component.manifest.folder + "/" + source.relativePath, type.line,
                       "a second class '" + type.name + "': one primary class per file");
        }
    }
}

void CheckThirdParty(const SystemModel& model, Report& report) {
    for (const std::string& name : model.thirdParty) {
        const fs::path folder = model.root / "thirdparty" / name;
        bool hasLicense = false;
        for (const fs::directory_entry& entry : fs::directory_iterator(folder)) {
            std::string file = PathText(entry.path().filename());
            hasLicense = hasLicense || file.rfind("LICENSE", 0) == 0 || file.rfind("COPYING", 0) == 0;
        }
        if (!hasLicense || !fs::is_regular_file(folder / "VERSION")) {
            report.Add(12, "thirdparty/" + name, 0, "needs its LICENSE (or COPYING) and a VERSION file");
        }
        int wrappers = 0;
        for (const ComponentModel& component : model.components) {
            const auto& list = component.manifest.thirdParty;
            wrappers += std::find(list.begin(), list.end(), name) != list.end() ? 1 : 0;
        }
        if (wrappers != 1) {
            report.Add(12, "thirdparty/" + name, 0, "must be wrapped by exactly one component (thirdParty)");
        }
    }
}

}  // namespace

void CheckShape(const SystemModel& model, Report& report) {
    CheckTopLevelFolders(model, report);
    CheckCatchAllFolders(model, report);
    for (const ComponentModel& component : model.components) {
        CheckComponentShape(model, component, report);
        if (component.manifest.linked) {
            continue;
        }
        for (const ScannedSource& source : component.sources) {
            CheckFileName(component, source, report);
            CheckOneClassPerFile(component, source, report);
        }
    }
    CheckThirdParty(model, report);
}

}  // namespace RuleCheck
