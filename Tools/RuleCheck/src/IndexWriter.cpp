// The index: per component its binary, folder, layer, kind, dependencies, users, exports and line counts. The text
// depends only on the code (no dates, sorted lists), so it changes exactly when the code does.
#include "IndexWriter.hpp"

#include "Json.hpp"

#include <fstream>

namespace RuleCheck {
namespace {

struct ComponentTotals {
    int files = 0;
    int lines = 0;
    int publicHeaderLines = 0;
    std::string largestFile;
    int largestFileLines = 0;
    std::string longestFunction;
    int longestFunctionLines = 0;
};

ComponentTotals Measure(const ComponentModel& component) {
    ComponentTotals totals;
    if (component.manifest.migrated) {
        totals.files = static_cast<int>(component.sources.size());  // its lines are not kept
        return totals;
    }
    for (const ScannedSource& source : component.sources) {
        ++totals.files;
        totals.lines += source.LineCount();
        totals.publicHeaderLines += source.IsPublicHeader() ? source.LineCount() : 0;
        if (source.LineCount() > totals.largestFileLines) {
            totals.largestFileLines = source.LineCount();
            totals.largestFile = source.relativePath;
        }
        for (const FunctionSpan& function : source.functions) {
            if (function.LineCount() > totals.longestFunctionLines) {
                totals.longestFunctionLines = function.LineCount();
                totals.longestFunction = function.name;
            }
        }
    }
    return totals;
}

std::vector<std::string> UsersOf(const SystemModel& model, const ComponentModel& component) {
    std::vector<std::string> users;
    for (const ComponentModel& other : model.components) {
        for (const std::string& dependency : other.manifest.dependencies) {
            if (dependency == component.manifest.BinaryName()) {
                users.push_back(other.manifest.BinaryName());
            }
        }
    }
    return users;
}

JsonValue StringArray(const std::vector<std::string>& items) {
    JsonValue array = JsonValue::MakeArray();
    for (const std::string& item : items) {
        array.Append(JsonValue::MakeString(item));
    }
    return array;
}

JsonValue ComponentJson(const SystemModel& model, const ComponentModel& component) {
    const ComponentManifest& manifest = component.manifest;
    ComponentTotals totals = Measure(component);
    JsonValue json = JsonValue::MakeObject();
    json.Set("binary", JsonValue::MakeString(manifest.BinaryName()));
    json.Set("folder", JsonValue::MakeString(manifest.folder));
    json.Set("layer", JsonValue::MakeString(manifest.layer));
    json.Set("kind", JsonValue::MakeString(manifest.kind));
    json.Set("description", JsonValue::MakeString(manifest.description));
    json.Set("dependencies", StringArray(manifest.dependencies));
    json.Set("usedBy", StringArray(UsersOf(model, component)));
    JsonValue exports = JsonValue::MakeArray();
    for (const ExportEntry& entry : manifest.exports) {
        JsonValue item = JsonValue::MakeObject();
        item.Set("name", JsonValue::MakeString(entry.name));
        if (entry.ordinal != 0) {
            item.Set("ordinal", JsonValue::MakeNumber(entry.ordinal));
        }
        exports.Append(std::move(item));
    }
    json.Set("exports", std::move(exports));
    if (manifest.migrated) {
        JsonValue migrated = JsonValue::MakeObject();
        migrated.Set("from", StringArray(manifest.migratedFrom));
        json.Set("migrated", std::move(migrated));
        json.Set("files", JsonValue::MakeNumber(totals.files));
        return json;
    }
    if (manifest.linked) {
        json.Set("linked", JsonValue::MakeBoolean(true));
    }
    json.Set("files", JsonValue::MakeNumber(totals.files));
    json.Set("lines", JsonValue::MakeNumber(totals.lines));
    json.Set("publicHeaderLines", JsonValue::MakeNumber(totals.publicHeaderLines));
    json.Set("largestFile", JsonValue::MakeString(totals.largestFile));
    json.Set("largestFileLines", JsonValue::MakeNumber(totals.largestFileLines));
    if (manifest.linked) {
        return json;
    }
    json.Set("longestFunction", JsonValue::MakeString(totals.longestFunction));
    json.Set("longestFunctionLines", JsonValue::MakeNumber(totals.longestFunctionLines));
    return json;
}

std::string JoinOrDash(const std::vector<std::string>& items) {
    std::string text;
    for (const std::string& item : items) {
        text += (text.empty() ? "" : ", ") + item;
    }
    return text.empty() ? "-" : text;
}

void AppendComponentSection(const SystemModel& model, const ComponentModel& component, std::string& out) {
    const ComponentManifest& manifest = component.manifest;
    ComponentTotals totals = Measure(component);
    out += "\n## " + manifest.BinaryName() + "\n\n";
    out += manifest.description + "\n\n";
    out += "- Folder: `" + manifest.folder + "/` (layer " + manifest.layer + ")\n";
    out += "- Depends on: " + JoinOrDash(manifest.dependencies) + "\n";
    out += "- Used by: " + JoinOrDash(UsersOf(model, component)) + "\n";
    if (manifest.migrated) {
        out += "- Migrated from: " + JoinOrDash(manifest.migratedFrom) +
               " (not yet under every rule; see RULES.md, Migrated components)\n";
        out += "- Size: " + std::to_string(totals.files) + " source files\n";
        return;
    }
    out += "- Size: " + std::to_string(totals.files) + " files, " + std::to_string(totals.lines) +
           " lines; largest file " + totals.largestFile + " (" + std::to_string(totals.largestFileLines) +
           ")";
    if (manifest.linked) {
        out += "\n- Linked into the program; its interface is its C++ headers\n";
        return;
    }
    out += "; longest function " + (totals.longestFunction.empty() ? "-" : totals.longestFunction) + " (" +
           std::to_string(totals.longestFunctionLines) + ")\n";
    if (manifest.exports.empty()) {
        return;
    }
    out += "\n| Ordinal | Export |\n|---:|---|\n";
    for (const ExportEntry& entry : manifest.exports) {
        out += "| " + (entry.ordinal != 0 ? std::to_string(entry.ordinal) : std::string("-")) + " | `" +
               entry.name + "` |\n";
    }
}

// The file's text with carriage returns dropped: a checkout may turn the index's LF line ends into CRLF.
bool SameAsOnDisk(const std::filesystem::path& path, const std::string& text) {
    std::string current;
    if (!ReadTextFile(path, current)) {
        return false;
    }
    std::erase(current, '\r');
    return current == text;
}

bool WriteIfChanged(const std::filesystem::path& path, const std::string& text) {
    if (SameAsOnDisk(path, text)) {
        return true;
    }
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << text;
    return static_cast<bool>(file);
}

}  // namespace

std::string BuildIndexJson(const SystemModel& model) {
    JsonValue root = JsonValue::MakeObject();
    root.Set("generatedBy", JsonValue::MakeString("Tools/RuleCheck: do not edit"));
    root.Set("rules", JsonValue::MakeString("RULES.md"));
    JsonValue components = JsonValue::MakeArray();
    int lines = 0;
    int exports = 0;
    int migratedCount = 0;
    for (const ComponentModel& component : model.components) {
        migratedCount += component.manifest.migrated ? 1 : 0;
        components.Append(ComponentJson(model, component));
        lines += Measure(component).lines;
        exports += static_cast<int>(component.manifest.exports.size());
    }
    root.Set("components", std::move(components));
    JsonValue totals = JsonValue::MakeObject();
    totals.Set("components", JsonValue::MakeNumber(static_cast<std::int64_t>(model.components.size())));
    totals.Set("lines", JsonValue::MakeNumber(lines));
    totals.Set("exports", JsonValue::MakeNumber(exports));
    if (migratedCount != 0) {
        totals.Set("migratedComponents", JsonValue::MakeNumber(migratedCount));
    }
    root.Set("totals", std::move(totals));
    return WriteJson(root);
}

std::string BuildIndexMarkdown(const SystemModel& model) {
    std::string out = "# The index of CodeBreakerV2\n\n";
    out += "Generated by `Tools/RuleCheck` on every build (rule 9 of [RULES.md](RULES.md)); do not edit. The "
           "same data, for tools: [index.json](index.json).\n\n";
    out += "| Binary | Folder | Layer | Depends on | Exports | Files | Lines |\n|---|---|---|---|---:|---:|---:|\n";
    for (const ComponentModel& component : model.components) {
        const ComponentManifest& manifest = component.manifest;
        ComponentTotals totals = Measure(component);
        out += "| " + manifest.BinaryName() + " | `" + manifest.folder + "` | " + manifest.layer + " | " +
               JoinOrDash(manifest.dependencies) + " | " + std::to_string(manifest.exports.size()) + " | " +
               std::to_string(totals.files) + " | " +
               (manifest.migrated ? std::string("-") : std::to_string(totals.lines)) + " |\n";
    }
    for (const ComponentModel& component : model.components) {
        AppendComponentSection(model, component, out);
    }
    return out;
}

bool WriteIndex(const SystemModel& model) {
    bool markdown = WriteIfChanged(model.root / "INDEX.md", BuildIndexMarkdown(model));
    bool json = WriteIfChanged(model.root / "index.json", BuildIndexJson(model));
    return markdown && json;
}

void CheckIndex(const SystemModel& model, Report& report) {
    if (!SameAsOnDisk(model.root / "INDEX.md", BuildIndexMarkdown(model))) {
        report.Add(9, "INDEX.md", 0, "differs from the code: build, then commit the regenerated index");
    }
    if (!SameAsOnDisk(model.root / "index.json", BuildIndexJson(model))) {
        report.Add(9, "index.json", 0, "differs from the code: build, then commit the regenerated index");
    }
}

}  // namespace RuleCheck
