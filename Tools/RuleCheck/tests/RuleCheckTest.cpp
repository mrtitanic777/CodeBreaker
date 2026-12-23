// RuleCheck's tests: the JSON reader and writer, the code stripper and the structure scan the index counts lines with.
#include "IndexWriter.hpp"
#include "Json.hpp"
#include "Rules.hpp"
#include "SourceScan.hpp"
#include "SystemModel.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <string>

namespace {

int failures = 0;

void Expect(bool condition, const char* what, int line) {
    if (!condition) {
        std::cerr << "RuleCheckTest.cpp(" << line << "): failed: " << what << '\n';
        ++failures;
    }
}

#define EXPECT(condition) Expect((condition), #condition, __LINE__)

void TestJsonRoundTrip() {
    std::string error;
    auto json = RuleCheck::ParseJson("{\"name\": \"Core\", \"exports\": [{\"name\": \"A\", \"ordinal\": 7}],"
                                     " \"flag\": true, \"none\": null, \"text\": \"a\\\"b\\u0041\"}",
                                     error);
    EXPECT(json.has_value());
    EXPECT(json->Find("name")->AsString() == "Core");
    EXPECT(json->Find("exports")->Elements()[0].Find("ordinal")->AsInteger() == 7);
    EXPECT(json->Find("flag")->AsBoolean());
    EXPECT(json->Find("text")->AsString() == "a\"bA");
    std::string written = RuleCheck::WriteJson(*json);
    auto again = RuleCheck::ParseJson(written, error);
    EXPECT(again.has_value() && RuleCheck::WriteJson(*again) == written);
    EXPECT(!RuleCheck::ParseJson("{\"a\": }", error).has_value() && !error.empty());
    EXPECT(!RuleCheck::ParseJson("[1, 2.5]", error).has_value());
}

void TestStripCode() {
    std::string stripped = RuleCheck::StripCode("int a; // class\nchar b = '{'; const char* c = \"}\";\n"
                                                "/* namespace */ int d = 1'000;\n");
    EXPECT(stripped.find("class") == std::string::npos);
    EXPECT(stripped.find("namespace") == std::string::npos);
    EXPECT(stripped.find('{') == std::string::npos && stripped.find('}') == std::string::npos);
    EXPECT(stripped.find("1'000") != std::string::npos);
    EXPECT(std::count(stripped.begin(), stripped.end(), '\n') == 3);
    std::string raw = RuleCheck::StripCode("auto s = R\"x(a { b)x\"; int e;\n");
    EXPECT(raw.find('{') == std::string::npos && raw.find("int e;") != std::string::npos);
}

void TestFunctionSpans() {
    const char* text =
        "namespace Space {\n"                       // 1
        "class Widget {\n"                          // 2
        "public:\n"                                 // 3
        "    Widget(int a) : a_{a}, b_(a) {\n"      // 4
        "        if (a) { ++a_; }\n"                // 5
        "    }\n"                                   // 6
        "    int Get() const { return a_; }\n"      // 7
        "private:\n"                                // 8
        "    int a_{0};\n"                          // 9
        "    int b_;\n"                             // 10
        "};\n"                                      // 11
        "int Free(int x)\n"                         // 12
        "{\n"                                       // 13
        "    auto f = [](int y) { return y; };\n"   // 14
        "    return f(x);\n"                        // 15
        "}\n"                                       // 16
        "const int table[] = {1, 2};\n"             // 17
        "}  // namespace Space\n";                  // 18
    RuleCheck::ScannedSource source = RuleCheck::ScanSource("src/Widget.cpp", text);
    EXPECT(source.functions.size() == 3);
    if (source.functions.size() == 3) {
        EXPECT(source.functions[0].name == "Widget" && source.functions[0].firstLine == 4 &&
               source.functions[0].lastLine == 6);
        EXPECT(source.functions[1].name == "Get" && source.functions[1].LineCount() == 1);
        EXPECT(source.functions[2].name == "Free" && source.functions[2].firstLine == 13 &&
               source.functions[2].lastLine == 16);
    }
    EXPECT(source.types.size() == 1 && source.types[0].isClass && source.types[0].hasMemberFunctions);
}

void TestTypesAndIncludes() {
    const char* text =
        "#include \"CbCore.h\"\n"
        "#include <vector>\n"
        "namespace {\n"
        "class Hidden { void f(); };\n"
        "}\n"
        "template <class T> struct Holder { T value; };\n"
        "enum class Kind { A, B };\n"
        "class Shown { public: void g(); };\n";
    RuleCheck::ScannedSource source = RuleCheck::ScanSource("include/Thing.hpp", text);
    EXPECT(source.includes.size() == 2 && source.includes[0].target == "CbCore.h" &&
           source.includes[1].target == "vector");
    EXPECT(source.IsPublicHeader() && !source.IsTest());
    EXPECT(source.types.size() == 4);
    if (source.types.size() == 4) {
        EXPECT(source.types[0].name == "Hidden" && source.types[0].isDetail && source.types[0].isClass);
        EXPECT(source.types[1].name == "Holder" && !source.types[1].isClass);
        EXPECT(source.types[2].name == "Kind" && !source.types[2].isClass);
        EXPECT(source.types[3].name == "Shown" && !source.types[3].isDetail && source.types[3].hasMemberFunctions);
    }
    EXPECT(RuleCheck::HasWord("a CbCore_Open(", "CbCore_Open"));
    EXPECT(!RuleCheck::HasWord("CbCore_OpenObject", "CbCore_Open"));
}

// ---- Migrated components: small repositories written under the working folder (the build folder) and checked ----

namespace fs = std::filesystem;

struct Fixture {
    fs::path root;

    explicit Fixture(const std::string& name) : root(fs::current_path() / "rulecheck-fixtures" / name) {
        fs::remove_all(root);
        fs::create_directories(root);
        Write("RULES.md", "fixture\n");
    }
    ~Fixture() { fs::remove_all(root); }

    void Write(const std::string& relative, const std::string& text) const {
        fs::path path = root / relative;
        fs::create_directories(path.parent_path());
        std::ofstream(path, std::ios::binary) << text;
    }

    // A component with every file the rules ask of an ordinary one; `extra` is added to component.json.
    void Component(const std::string& folder, const std::string& name, const std::string& kind,
                   const std::string& layer, const std::string& prefix, const std::string& dependencies,
                   const std::string& extra = "") const {
        Write(folder + "/component.json",
              "{\"name\": \"" + name + "\", \"kind\": \"" + kind + "\", \"layer\": \"" + layer + "\", \"prefix\": \"" +
                  prefix + "\", \"description\": \"d\", \"dependencies\": [" + dependencies + "], \"exports\": []" +
                  extra + "}");
        Write(folder + "/README.md", "# " + name + "\n## Purpose\np\n## Exports\ne\n## Dependencies\nd\n");
        Write(folder + "/CMakeLists.txt", "cb_component()\n");
    }

    void Ordinary(const std::string& folder, const std::string& name, const std::string& kind,
                  const std::string& layer, const std::string& prefix, const std::string& dependencies) const {
        Component(folder, name, kind, layer, prefix, dependencies);
        Write(folder + "/include/.gitkeep", "");
        Write(folder + "/src/" + name + "Code.cpp", "int Thing() { return 1; }\n");
        Write(folder + "/tests/" + name + "Test.cpp", "int main() { return 0; }\n");
    }

    // A migrated component whose src/ breaks rules 3, 4, 6, 7, 11 and 13 on purpose, in a folder named `common`.
    void Migrated(const std::string& folder, const std::string& name, const std::string& layer,
                  const std::string& dependencies, const std::string& kind = "lib") const {
        Component(folder, name, kind, layer, "", dependencies, ", \"migrated\": {\"from\": [\"src/old\"]}");
        Write(folder + "/src/old/common/bad_name.cpp",
              "#include <windows.h>\n#include \"../up.h\"\n#include \"Elsewhere.h\"\n#ifdef _WIN32\n#endif\n"
              "class One {};\nclass Two {};\n#define CB_STATUS_X 1\n");
        Write(folder + "/src/old/deep/deeper/thing_test.cpp", "int main() { return 0; }\n");
        Write(folder + "/src/old/header.hpp", "namespace x { class Y {}; }\n");
    }

    std::vector<RuleCheck::Violation> Check() const {
        RuleCheck::Report report;
        RuleCheck::SystemModel model = RuleCheck::LoadSystem(root, report);
        RuleCheck::CheckAllRules(model, report);
        return report.Violations();
    }
};

std::set<int> RulesOf(const std::vector<RuleCheck::Violation>& violations) {
    std::set<int> rules;
    for (const RuleCheck::Violation& violation : violations) {
        rules.insert(violation.rule);
    }
    return rules;
}

bool Has(const std::vector<RuleCheck::Violation>& violations, int rule, const std::string& pathPart) {
    return std::any_of(violations.begin(), violations.end(), [&](const RuleCheck::Violation& violation) {
        return violation.rule == rule && violation.path.find(pathPart) != std::string::npos;
    });
}

void TestMigratedComponentSkipsRules() {
    Fixture fixture("skips");
    fixture.Ordinary("Kernel/Platform", "Platform", "dll", "platform", "CbPlatform_", "");
    fixture.Migrated("Drivers/Formats", "Formats", "driver", "\"Platform.dll\"");
    auto violations = fixture.Check();
    for (const RuleCheck::Violation& violation : violations) {
        std::cerr << "unexpected: R" << violation.rule << " " << violation.path << ": " << violation.message << '\n';
    }
    EXPECT(violations.empty());  // no include/ or tests/, empty prefix, lib in the driver layer, bad names, all fine
}

void TestMigratedComponentKeepsOnlyIncludes() {
    Fixture fixture("counted");
    fixture.Migrated("Drivers/Formats", "Formats", "driver", "");
    RuleCheck::Report report;
    RuleCheck::SystemModel model = RuleCheck::LoadSystem(fixture.root, report);
    EXPECT(model.components.size() == 1);
    if (model.components.size() == 1) {
        const RuleCheck::ComponentModel& component = model.components[0];
        EXPECT(component.manifest.migrated && component.manifest.migratedFrom.size() == 1 &&
               component.manifest.migratedFrom[0] == "src/old");
        EXPECT(component.sources.size() == 3);
        for (const RuleCheck::ScannedSource& source : component.sources) {
            EXPECT(source.lines.empty() && source.types.empty());
        }
        EXPECT(component.manifest.BinaryName() == "Formats.lib");
    }
}

void TestLinkedComponents() {
    Fixture fixture("linked");
    const auto linked = [&](const std::string& name, const std::string& dependencies) {
        const std::string folder = "Subsystems/" + name;
        fixture.Component(folder, name, "lib", "subsystem", "", dependencies, ", \"linked\": {\"target\": \"cb_x\"}");
        // C++ in a public header, two classes in a file and lower-case names: a linked component's own business
        fixture.Write(folder + "/include/" + name + "/api.hpp", "#include <string>\nnamespace x { class A {}; class B {}; }\n");
        fixture.Write(folder + "/src/inner/some_code.cpp", "int thing() { return 1; }\n");
        fixture.Write(folder + "/tests/some_test.cpp", "int main() { return 0; }\n");
    };
    linked("One", "\"Two.lib\"");  // a neighbour in its own layer
    linked("Two", "");
    fixture.Write("Subsystems/One/src/use.cpp", "#include \"Two/api.hpp\"\n");
    EXPECT(fixture.Check().empty());

    linked("Two", "\"One.lib\"");
    EXPECT(Has(fixture.Check(), 3, "component.json"));  // a cycle
    linked("Two", "");
    linked("One", "");
    EXPECT(Has(fixture.Check(), 3, "Subsystems/One/src/use.cpp"));  // undeclared
    linked("One", "\"Two.lib\"");
    fixture.Write("Subsystems/One/src/use.cpp", "#include \"inner/other.hpp\"\n");
    fixture.Write("Subsystems/Two/src/inner/other.hpp", "int other();\n");
    EXPECT(Has(fixture.Check(), 3, "Subsystems/One/src/use.cpp"));  // a private file of another part
    fixture.Write("Subsystems/One/src/use.cpp", "#ifdef _WIN32\n#endif\n");
    EXPECT(Has(fixture.Check(), 13, "Subsystems/One/src/use.cpp"));
    fixture.Write("Subsystems/One/src/use.cpp", "int use();\n");
    linked("One", "");
    fixture.Write("Subsystems/One/tests/borrow_test.cpp", "#include \"Two/api.hpp\"\n");  // a test may use a neighbour
    EXPECT(fixture.Check().empty());
    fs::remove_all(fixture.root / "Subsystems/One/tests");
    EXPECT(Has(fixture.Check(), 10, "Subsystems/One/tests"));
}

void TestUnmarkedComponentIsHeldToEveryRule() {
    Fixture fixture("unmarked");
    fixture.Ordinary("Kernel/Platform", "Platform", "dll", "platform", "CbPlatform_", "");
    fixture.Migrated("Drivers/Formats", "Formats", "driver", "\"Platform.dll\"");
    // The same component without the mark: lib in the driver layer, empty prefix, no include/ or tests/, bad names.
    fixture.Component("Drivers/Formats", "Formats", "lib", "driver", "", "\"Platform.dll\"");
    fixture.Write("Drivers/Formats/include/Bad.h", "#include <vector>\nclass Bad {};\n");
    auto violations = fixture.Check();
    std::set<int> rules = RulesOf(violations);
    for (int rule : {2, 3, 4, 6, 10, 13}) {
        EXPECT(rules.count(rule) == 1);
    }
    EXPECT(Has(violations, 2, "Drivers/Formats/component.json"));  // kind and prefix
    EXPECT(Has(violations, 2, "Drivers/Formats"));                 // missing include/ and tests/
    EXPECT(Has(violations, 1, "common"));                          // catch-all folder name, outside a migrated src/
    // A src/ folder of a catch-all name is allowed only under the mark.
    EXPECT(Has(violations, 6, "bad_name.cpp"));
}

void TestMigratedRule3Relaxations() {
    Fixture fixture("rule3");
    fixture.Ordinary("Kernel/Platform", "Platform", "dll", "platform", "CbPlatform_", "");
    fixture.Migrated("Drivers/Alpha", "Alpha", "driver", "\"Beta.lib\"");  // a cycle ...
    fixture.Migrated("Drivers/Beta", "Beta", "driver", "\"Alpha.lib\", \"Gamma.lib\"");
    fixture.Migrated("Drivers/Gamma", "Gamma", "driver", "\"Alpha.lib\"");
    EXPECT(fixture.Check().empty());
    // An upward use is an error, and so is an undeclared one.
    fixture.Migrated("Sdk/High", "High", "sdk", "\"Alpha.lib\"");
    fixture.Migrated("Drivers/Gamma", "Gamma", "driver", "\"High.lib\"");
    EXPECT(Has(fixture.Check(), 3, "Drivers/Gamma/component.json"));
    fixture.Migrated("Drivers/Gamma", "Gamma", "driver", "");
    fixture.Write("Drivers/Alpha/include/alpha/alpha.hpp", "int a();\n");
    fixture.Write("Drivers/Gamma/src/gamma.cpp", "#include \"alpha/alpha.hpp\"\n");
    EXPECT(Has(fixture.Check(), 3, "Drivers/Gamma/src/gamma.cpp"));
    fs::remove(fixture.root / "Drivers/Gamma/src/gamma.cpp");

    // A dependency must still exist.
    fixture.Migrated("Drivers/Alpha", "Alpha", "driver", "\"Nothing.lib\"");
    EXPECT(Has(fixture.Check(), 3, "Drivers/Alpha/component.json"));
    fixture.Migrated("Drivers/Alpha", "Alpha", "driver", "\"Beta.lib\"");

    // A migrated component still may not depend upward on one that is not migrated.
    fixture.Ordinary("Shells/Top", "Top", "exe", "shell", "", "");
    fixture.Migrated("Drivers/Alpha", "Alpha", "driver", "\"Top.exe\"");
    EXPECT(Has(fixture.Check(), 3, "Drivers/Alpha/component.json"));
}

void TestUnmarkedComponentKeepsRule3() {
    Fixture fixture("rule3plain");
    fixture.Ordinary("Kernel/Platform", "Platform", "dll", "platform", "CbPlatform_", "");
    fixture.Migrated("Sdk/Old", "Old", "sdk", "\"Platform.dll\"");
    // An ordinary driver may depend on a migrated component only in a lower layer: this one is higher.
    fixture.Ordinary("Drivers/Plain", "Plain", "dll", "driver", "CbPlain_", "\"Old.lib\"");
    EXPECT(Has(fixture.Check(), 3, "Drivers/Plain/component.json"));
    // Lower: allowed, once declared.
    fixture.Migrated("Kernel/Base", "Base", "core", "\"Platform.dll\"");
    fixture.Ordinary("Drivers/Plain", "Plain", "dll", "driver", "CbPlain_", "\"Base.lib\"");
    fixture.Write("Drivers/Plain/src/PlainCode.cpp", "int Thing() { return 1; }\n");
    fixture.Write("Kernel/Base/include/Base.h", "int base(void);\n");
    EXPECT(fixture.Check().empty());
    // An undeclared include of the migrated component's public header is still an error.
    fixture.Ordinary("Drivers/Plain", "Plain", "dll", "driver", "CbPlain_", "");
    fixture.Write("Drivers/Plain/src/PlainCode.cpp", "#include \"Base.h\"\nint Thing() { return 1; }\n");
    EXPECT(Has(fixture.Check(), 3, "Drivers/Plain/src/PlainCode.cpp"));
    // A cycle that goes through an ordinary component is an error (as is the upward use that makes it).
    fixture.Ordinary("Drivers/Plain", "Plain", "dll", "driver", "CbPlain_", "\"Base.lib\"");
    fixture.Migrated("Kernel/Base", "Base", "core", "\"Plain.dll\"");
    auto cycle = fixture.Check();
    EXPECT(std::any_of(cycle.begin(), cycle.end(), [](const RuleCheck::Violation& violation) {
        return violation.rule == 3 && violation.message.find("dependency cycle") != std::string::npos;
    }));
}

void TestMigratedShapeRules() {
    Fixture fixture("shape");
    fixture.Migrated("Drivers/Formats", "Formats", "driver", "");
    EXPECT(fixture.Check().empty());
    // Still required: src/, README.md with its sections, component.json fields and group/layer.
    fs::remove_all(fixture.root / "Drivers/Formats/src");
    EXPECT(Has(fixture.Check(), 2, "Drivers/Formats"));
    fixture.Migrated("Drivers/Formats", "Formats", "driver", "");
    fixture.Write("Drivers/Formats/README.md", "# Formats\n## Purpose\n");
    EXPECT(Has(fixture.Check(), 2, "README.md"));
    fixture.Migrated("Drivers/Formats", "Formats", "subsystem", "");
    EXPECT(Has(fixture.Check(), 1, "component.json"));  // rule 1: Drivers/ holds drivers
    fixture.Migrated("Drivers/Formats", "Formats", "driver", "", "exe");
    EXPECT(Has(fixture.Check(), 2, "component.json"));  // exe only in the shell layer
    fixture.Migrated("Shells/Formats", "Formats", "shell", "", "exe");
    fs::remove_all(fixture.root / "Drivers");
    EXPECT(fixture.Check().empty());
    // The mark must be an object with 'from'.
    fixture.Component("Shells/Formats", "Formats", "exe", "shell", "", "", ", \"migrated\": {}");
    EXPECT(Has(fixture.Check(), 2, "Shells/Formats/component.json"));
    // A catch-all folder outside src/ of a migrated component is still rule 1.
    fixture.Migrated("Shells/Formats", "Formats", "shell", "", "exe");
    fixture.Write("Shells/Formats/include/shared/Thing.h", "int x;\n");
    EXPECT(Has(fixture.Check(), 1, "include/shared"));
}

void TestRootFolders() {
    Fixture fixture("roots");
    for (const char* folder : {"Migration", "config", "tests", "samples", "docs", "CMake"}) {
        fixture.Write(std::string(folder) + "/file.txt", "x\n");
    }
    fixture.Write("config/java/util/data.txt", "x\n");  // old data keeps its folder names
    fixture.Write("samples/common/data.txt", "x\n");
    EXPECT(fixture.Check().empty());
    fixture.Write("docs/util/data.txt", "x\n");  // docs are not exempt
    EXPECT(Has(fixture.Check(), 1, "docs/util"));
    fs::remove_all(fixture.root / "docs/util");
    fixture.Write("stray/file.txt", "x\n");
    auto violations = fixture.Check();
    EXPECT(violations.size() == 1 && Has(violations, 1, "stray"));
}

void TestMigratedIndex() {
    Fixture fixture("index");
    fixture.Ordinary("Kernel/Platform", "Platform", "dll", "platform", "CbPlatform_", "");
    fixture.Migrated("Drivers/Formats", "Formats", "driver", "\"Platform.dll\"");
    RuleCheck::Report report;
    RuleCheck::SystemModel model = RuleCheck::LoadSystem(fixture.root, report);
    std::string json = RuleCheck::BuildIndexJson(model);
    std::string markdown = RuleCheck::BuildIndexMarkdown(model);
    EXPECT(json.find("\"migrated\"") != std::string::npos && json.find("src/old") != std::string::npos);
    EXPECT(json.find("\"migratedComponents\": 1") != std::string::npos);
    EXPECT(markdown.find("Migrated from: src/old") != std::string::npos);
    EXPECT(markdown.find("| Formats.lib | `Drivers/Formats` | driver | Platform.dll | 0 | 3 | - |") !=
           std::string::npos);
    EXPECT(markdown.find("bad_name") == std::string::npos && json.find("bad_name") == std::string::npos);
    // An index without a migrated component has no migrated keys.
    fs::remove_all(fixture.root / "Drivers");
    RuleCheck::SystemModel plain = RuleCheck::LoadSystem(fixture.root, report);
    EXPECT(RuleCheck::BuildIndexJson(plain).find("migrated") == std::string::npos);
}

}  // namespace

int main() {
    TestJsonRoundTrip();
    TestStripCode();
    TestFunctionSpans();
    TestTypesAndIncludes();
    TestMigratedComponentSkipsRules();
    TestMigratedComponentKeepsOnlyIncludes();
    TestLinkedComponents();
    TestUnmarkedComponentIsHeldToEveryRule();
    TestMigratedRule3Relaxations();
    TestUnmarkedComponentKeepsRule3();
    TestMigratedShapeRules();
    TestRootFolders();
    TestMigratedIndex();
    if (failures != 0) {
        std::cerr << failures << " checks failed\n";
        return 1;
    }
    std::cout << "RuleCheck tests passed\n";
    return 0;
}
