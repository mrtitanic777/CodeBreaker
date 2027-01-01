// LoadSystem: finds every component under the group folders, reads its component.json and scans its sources.
#include "SystemModel.hpp"

#include "Json.hpp"

#include <algorithm>
#include <fstream>
#include <future>
#include <string_view>

namespace RuleCheck {

std::string PathText(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

std::string GenericPathText(const std::filesystem::path& path) {
    const std::u8string text = path.generic_u8string();
    return std::string(text.begin(), text.end());
}

namespace fs = std::filesystem;

namespace {

bool IsSourceFile(const fs::path& path) {
    std::string extension = PathText(path.extension());
    return extension == ".c" || extension == ".cpp" || extension == ".h" || extension == ".hpp" || extension == ".inc";
}

std::string RelativeText(const fs::path& path, const fs::path& base) {
    return GenericPathText(path.lexically_relative(base));
}

bool ReadStringMember(const JsonValue& json, const char* name, std::string& out) {
    const JsonValue* value = json.Find(name);
    if (value == nullptr || !value->IsString()) {
        return false;
    }
    out = value->AsString();
    return true;
}

bool ReadStringArray(const JsonValue& json, const char* name, std::vector<std::string>& out, bool required) {
    const JsonValue* value = json.Find(name);
    if (value == nullptr) {
        return !required;
    }
    if (!value->IsArray()) {
        return false;
    }
    for (const JsonValue& element : value->Elements()) {
        if (!element.IsString()) {
            return false;
        }
        out.push_back(element.AsString());
    }
    return true;
}

bool ReadExports(const JsonValue& json, std::vector<ExportEntry>& out) {
    const JsonValue* value = json.Find("exports");
    if (value == nullptr || !value->IsArray()) {
        return false;
    }
    for (const JsonValue& element : value->Elements()) {
        const JsonValue* name = element.Find("name");
        const JsonValue* ordinal = element.Find("ordinal");
        if (name == nullptr || !name->IsString() || (ordinal != nullptr && !ordinal->IsNumber())) {
            return false;
        }
        out.push_back({name->AsString(), ordinal != nullptr ? static_cast<int>(ordinal->AsInteger()) : 0});
    }
    return true;
}

// Reads "parts": [{"name": "Core.dll", "base": 0}, {"name": "decompiler.exe", "of": "Core.Decompiler.lib"}, ...].
bool ReadParts(const JsonValue& json, std::vector<PartEntry>& out) {
    const JsonValue* value = json.Find("parts");
    if (value == nullptr) {
        return true;
    }
    if (!value->IsArray()) {
        return false;
    }
    for (const JsonValue& element : value->Elements()) {
        const JsonValue* name = element.Find("name");
        const JsonValue* base = element.Find("base");
        const JsonValue* of = element.Find("of");
        if (name == nullptr || !name->IsString() || (base != nullptr && !base->IsNumber()) || (of != nullptr && !of->IsString())) {
            return false;
        }
        out.push_back({name->AsString(), base != nullptr ? static_cast<int>(base->AsInteger()) : 0, of != nullptr ? of->AsString() : ""});
    }
    return true;
}

// Reads linked's "apart": [{"folder": "src/xbox360/runtime", "why": "..."}, ...]. False when it is there but is not that.
bool ReadApart(const JsonValue& linked, const fs::path& folder, ComponentManifest& manifest) {
    const JsonValue* value = linked.Find("apart");
    if (value == nullptr) {
        return true;
    }
    if (!value->IsArray()) {
        return false;
    }
    for (const JsonValue& item : value->Elements()) {
        std::string path;
        std::string why;
        if (!item.IsObject() || !ReadStringMember(item, "folder", path) || !ReadStringMember(item, "why", why) || why.empty() ||
            (path != "src" && path.rfind("src/", 0) != 0) || !fs::is_directory(folder / path)) {
            return false;
        }
        manifest.apart.push_back(path);
    }
    return true;
}

void LoadManifest(ComponentModel& component, const fs::path& folder, Report& report) {
    const std::string manifestPath = component.manifest.folder + "/component.json";
    std::string text;
    if (!ReadTextFile(folder / "component.json", text)) {
        report.Add(2, manifestPath, 0, "missing component.json");
        return;
    }
    std::string error;
    std::optional<JsonValue> json = ParseJson(text, error);
    if (!json || !json->IsObject()) {
        report.Add(2, manifestPath, 0, "not a JSON object: " + error);
        return;
    }
    ComponentManifest& manifest = component.manifest;
    if (json->Find("migrated") != nullptr) {
        report.Add(2, manifestPath, 0, "'migrated' is no longer a kind of component: make it 'linked' (RULES.md, Linked components)");
        return;
    }
    const JsonValue* linked = json->Find("linked");
    std::string target;
    if (linked != nullptr && (!linked->IsObject() || !ReadStringMember(*linked, "target", target))) {
        report.Add(2, manifestPath, 0, "'linked' must be an object with 'target'");
        return;
    }
    if (linked != nullptr && !ReadApart(*linked, folder, manifest)) {
        report.Add(2, manifestPath, 0, "'apart' must be an array of {folder, why}: a folder under src/ and the reason");
        return;
    }
    manifest.linked = linked != nullptr;
    bool valid = ReadStringMember(*json, "name", manifest.name) && ReadStringMember(*json, "kind", manifest.kind) &&
                 ReadStringMember(*json, "layer", manifest.layer) &&
                 ReadStringMember(*json, "prefix", manifest.prefix) &&
                 ReadStringMember(*json, "description", manifest.description) &&
                 ReadStringArray(*json, "dependencies", manifest.dependencies, true) &&
                 ReadStringArray(*json, "thirdParty", manifest.thirdParty, false) &&
                 ReadStringArray(*json, "managers", manifest.managers, false) && ReadExports(*json, manifest.exports);
    if (json->Find("forwards") != nullptr && !ReadStringMember(*json, "forwards", manifest.forwards)) {
        report.Add(2, manifestPath, 0, "'forwards' must be the name of the DLL whose exports it passes on");
        return;
    }
    if (!ReadParts(*json, manifest.parts)) {
        report.Add(2, manifestPath, 0, "'parts' must be an array of {name, base} or {name, of}: the binaries inside this program");
        return;
    }
    if (!valid) {
        report.Add(2, manifestPath, 0,
                   "needs name, kind, layer, prefix and description (strings), dependencies (an array of binary "
                   "names) and exports (an array of {name, ordinal})");
        return;
    }
    component.manifestValid = true;
}

void ScanSources(ComponentModel& component, const fs::path& folder) {
    for (const char* part : {"include", "src", "tests"}) {
        fs::path partFolder = folder / part;
        if (!fs::is_directory(partFolder)) {
            continue;
        }
        for (const fs::directory_entry& entry : fs::recursive_directory_iterator(partFolder)) {
            if (!entry.is_regular_file() || !IsSourceFile(entry.path())) {
                continue;
            }
            std::string text;
            if (!ReadTextFile(entry.path(), text)) {
                continue;
            }
            std::string relative = RelativeText(entry.path(), folder);
            if (!component.manifest.linked) {
                component.sources.push_back(ScanSource(std::move(relative), text));
                continue;
            }
            component.sources.push_back(ScanIncludes(std::move(relative), text));
        }
    }
    std::sort(component.sources.begin(), component.sources.end(),
              [](const ScannedSource& a, const ScannedSource& b) { return a.relativePath < b.relativePath; });
}

std::vector<fs::path> SortedSubfolders(const fs::path& folder) {
    std::vector<fs::path> folders;
    if (fs::is_directory(folder)) {
        for (const fs::directory_entry& entry : fs::directory_iterator(folder)) {
            if (entry.is_directory()) {
                folders.push_back(entry.path());
            }
        }
    }
    std::sort(folders.begin(), folders.end());
    return folders;
}

}  // namespace

std::string ComponentManifest::BinaryName() const {
    if (kind == "tool") {
        return name + ".exe";
    }
    return name + "." + kind;
}

const ComponentModel* SystemModel::FindByBinary(const std::string& binaryName) const {
    for (const ComponentModel& component : components) {
        if (component.manifestValid && component.manifest.BinaryName() == binaryName) {
            return &component;
        }
    }
    return nullptr;
}

const std::vector<std::string>& GroupNames() {
    static const std::vector<std::string> groups = {"kernel", "drivers", "subsystems", "sdk", "shells", "tools"};
    return groups;
}

bool GroupAllowsLayer(const std::string& group, const std::string& layer) {
    return (group == "kernel" && (layer == "platform" || layer == "core")) ||
           (group == "drivers" && layer == "driver") || (group == "subsystems" && layer == "subsystem") ||
           (group == "sdk" && layer == "sdk") || (group == "shells" && layer == "shell") ||
           (group == "tools" && layer == "tool");
}

int LayerRank(const std::string& layer) {
    if (layer == "platform") return 0;
    if (layer == "core") return 1;
    if (layer == "driver" || layer == "subsystem") return 2;
    if (layer == "sdk") return 3;
    if (layer == "shell") return 4;
    return -1;
}

bool InternalKindAllowed(const std::string& kind, const std::string& layer) {
    return kind == "lib" || kind == KindOfLayer(layer);
}

std::string ComponentModel::ApartFolderOf(const std::string& relativePath) const {
    for (const std::string& folder : manifest.apart) {
        if (relativePath.rfind(folder + "/", 0) == 0) {
            return folder;
        }
    }
    return {};
}

bool ComponentModel::IsWhollyApart() const {
    return !manifest.apart.empty() && std::all_of(sources.begin(), sources.end(), [this](const ScannedSource& source) {
        return source.IsTest() || !ApartFolderOf(source.relativePath).empty();
    });
}

std::string KindOfLayer(const std::string& layer) {
    if (layer == "sdk") return "dll";
    if (layer == "shell") return "exe";
    if (layer == "tool") return "tool";
    return "dll";
}

bool ReadTextFile(const fs::path& path, std::string& text) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return false;
    }
    file.seekg(0, std::ios::end);
    text.resize(static_cast<std::size_t>(file.tellg()));
    file.seekg(0);
    file.read(text.data(), static_cast<std::streamsize>(text.size()));
    return static_cast<bool>(file);
}

SystemModel LoadSystem(const fs::path& root, Report& report) {
    SystemModel model;
    model.root = root;
    for (const std::string& group : GroupNames()) {
        for (const fs::path& folder : SortedSubfolders(root / group)) {
            if (RelativeText(folder, root) == ToolTestsFolder) {
                continue;
            }
            ComponentModel component;
            component.manifest.group = group;
            component.manifest.folder = RelativeText(folder, root);
            LoadManifest(component, folder, report);
            model.components.push_back(std::move(component));
        }
    }
    // (each component's sources on a thread of their own: this runs in every build)
    std::vector<std::future<void>> scans;
    for (ComponentModel& component : model.components) {
        scans.push_back(std::async(std::launch::async, [&component, &root] { ScanSources(component, root / component.manifest.folder); }));
    }
    for (std::future<void>& scan : scans) {
        scan.get();
    }
    // Lowest layer first, so the index reads from Platform up; build tools last.
    auto rank = [](const ComponentModel& component) {
        int layer = LayerRank(component.manifest.layer);
        return layer < 0 ? 100 : layer;
    };
    std::stable_sort(model.components.begin(), model.components.end(),
                     [&](const ComponentModel& a, const ComponentModel& b) { return rank(a) < rank(b); });
    for (const fs::path& folder : SortedSubfolders(root / "thirdparty")) {
        model.thirdParty.push_back(PathText(folder.filename()));
    }
    return model;
}

}  // namespace RuleCheck
