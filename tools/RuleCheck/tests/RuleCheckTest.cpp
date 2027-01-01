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

// ---- Components: small repositories written under the working folder (the build folder) and checked ----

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

    // A linked component (a library of the program) with the files its rules ask for.
    void Linked(const std::string& folder, const std::string& name, const std::string& layer,
                const std::string& dependencies, const std::string& kind = "lib") const {
        Component(folder, name, kind, layer, "", dependencies, ", \"linked\": {\"target\": \"cb_x\"}");
        Write(folder + "/include/" + name + "/header.hpp", "namespace x { class Y {}; class Z {}; }\n");
        Write(folder + "/src/old/bad_name.cpp", "#define CB_STATUS_X 1\nint thing() { return 1; }\n");
        Write(folder + "/tests/thing_test.cpp", "int main() { return 0; }\n");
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

void TestLinkedComponents() {
    Fixture fixture("linked");
    const auto linked = [&](const std::string& name, const std::string& dependencies) {
        const std::string folder = "subsystems/" + name;
        fixture.Component(folder, name, "lib", "subsystem", "", dependencies, ", \"linked\": {\"target\": \"cb_x\"}");
        // C++ in a public header, two classes in a file and lower-case names: a linked component's own business
        fixture.Write(folder + "/include/" + name + "/api.hpp", "#include <string>\nnamespace x { class A {}; class B {}; }\n");
        fixture.Write(folder + "/src/inner/some_code.cpp", "int thing() { return 1; }\n");
        fixture.Write(folder + "/tests/some_test.cpp", "int main() { return 0; }\n");
    };
    linked("One", "\"Two.lib\"");  // a neighbour in its own layer
    linked("Two", "");
    fixture.Write("subsystems/One/src/use.cpp", "#include \"Two/api.hpp\"\n");
    EXPECT(fixture.Check().empty());

    linked("Two", "\"One.lib\"");
    EXPECT(Has(fixture.Check(), 3, "component.json"));  // a cycle
    linked("Two", "");
    linked("One", "");
    EXPECT(Has(fixture.Check(), 3, "subsystems/One/src/use.cpp"));  // undeclared
    linked("One", "\"Two.lib\"");
    fixture.Write("subsystems/One/src/use.cpp", "#include \"inner/other.hpp\"\n");
    fixture.Write("subsystems/Two/src/inner/other.hpp", "int other();\n");
    EXPECT(Has(fixture.Check(), 3, "subsystems/One/src/use.cpp"));  // a private file of another part
    fixture.Write("subsystems/One/src/use.cpp", "#ifdef _WIN32\n#endif\n");
    EXPECT(Has(fixture.Check(), 13, "subsystems/One/src/use.cpp"));
    fixture.Write("subsystems/One/src/use.cpp", "int use();\n");
    linked("One", "");
    fixture.Write("subsystems/One/tests/config_use.cpp", "auto root = config.main_checkout();\n");  // another tree's configuration
    EXPECT(Has(fixture.Check(), 10, "subsystems/One/tests/config_use.cpp"));
    fixture.Write("subsystems/One/tests/config_use.cpp", "int config_use();  // not main_checkout()\n");
    EXPECT(fixture.Check().empty());
    fixture.Write("subsystems/One/src/inner/Windows/port.cpp", "#include <windows.h>\n");  // its own platform folder
    EXPECT(fixture.Check().empty());
    fixture.Write("subsystems/One/src/writer.cpp", "const char* text = R\"X(\n#include <windows.h>\n)X\";\n");  // text it writes
    EXPECT(fixture.Check().empty());
    fixture.Write("subsystems/One/src/writer.cpp", "const char* text = R\"X(\n)X\";\n#include <windows.h>\n");
    EXPECT(Has(fixture.Check(), 13, "subsystems/One/src/writer.cpp"));
    fixture.Write("subsystems/One/src/writer.cpp", "int write();\n");
    const std::string apart = R"(, "linked": {"target": "cb_x", "apart": [{"folder": "src/engine", "why": "another project's"}]})";
    fixture.Component("subsystems/One", "One", "lib", "subsystem", "", "\"Two.lib\"", apart);
    fixture.Write("subsystems/One/src/engine/a/deep.cpp", "#include <windows.h>\n#include \"../b/other.h\"\n");  // as it came
    EXPECT(fixture.Check().empty());
    fixture.Write("subsystems/One/src/engine/a/deep.cpp", "#include \"../../use.cpp\"\n");  // but not out of its folder
    EXPECT(Has(fixture.Check(), 3, "subsystems/One/src/engine/a/deep.cpp"));
    fixture.Component("subsystems/One", "One", "lib", "subsystem", "", "\"Two.lib\"",
                      R"(, "linked": {"target": "cb_x", "apart": [{"folder": "src/engine", "why": ""}]})");  // no reason given
    EXPECT(Has(fixture.Check(), 2, "subsystems/One/component.json"));
    fs::remove_all(fixture.root / "subsystems/One/src/engine");
    linked("One", "");
    fixture.Write("subsystems/One/src/use.cpp", "int use();\n");
    fixture.Write("subsystems/One/tests/borrow_test.cpp", "#include \"Two/api.hpp\"\n");  // a test may use a neighbour
    EXPECT(fixture.Check().empty());
    fs::remove_all(fixture.root / "subsystems/One/tests");
    EXPECT(Has(fixture.Check(), 10, "subsystems/One/tests"));
}

void TestUnmarkedComponentIsHeldToEveryRule() {
    Fixture fixture("unmarked");
    fixture.Ordinary("kernel/Platform", "Platform", "dll", "platform", "CbPlatform_", "");
    // lib in the driver layer, empty prefix, no include/ or tests/, bad names, the system's own headers
    fixture.Component("drivers/Formats", "Formats", "lib", "driver", "", "\"Platform.dll\"");
    fixture.Write("drivers/Formats/src/old/common/bad_name.cpp",
                  "#include <windows.h>\n#include \"../up.h\"\nclass One {};\nclass Two {};\n");
    fixture.Write("drivers/Formats/include/Bad.h", "#include <vector>\nclass Bad {};\n");
    auto violations = fixture.Check();
    std::set<int> rules = RulesOf(violations);
    for (int rule : {1, 2, 3, 4, 6, 10, 13}) {
        EXPECT(rules.count(rule) == 1);
    }
    EXPECT(Has(violations, 2, "drivers/Formats/component.json"));  // kind and prefix
    EXPECT(Has(violations, 1, "common"));                          // catch-all folder name
    EXPECT(Has(violations, 6, "bad_name.cpp"));
}

void TestUnmarkedComponentKeepsRule3() {
    Fixture fixture("rule3plain");
    fixture.Ordinary("kernel/Platform", "Platform", "dll", "platform", "CbPlatform_", "");
    fixture.Linked("sdk/Old", "Old", "sdk", "\"Platform.dll\"");
    // An ordinary driver may depend on a linked component only in a lower layer: this one is higher.
    fixture.Ordinary("drivers/Plain", "Plain", "dll", "driver", "CbPlain_", "\"Old.lib\"");
    EXPECT(Has(fixture.Check(), 3, "drivers/Plain/component.json"));
    // Lower: allowed, once declared.
    fixture.Linked("kernel/Base", "Base", "core", "\"Platform.dll\"");
    fixture.Ordinary("drivers/Plain", "Plain", "dll", "driver", "CbPlain_", "\"Base.lib\"");
    fixture.Write("drivers/Plain/src/PlainCode.cpp", "int Thing() { return 1; }\n");
    fixture.Write("kernel/Base/include/Base.h", "int base(void);\n");
    EXPECT(fixture.Check().empty());
    // An undeclared include of the linked component's public header is still an error.
    fixture.Ordinary("drivers/Plain", "Plain", "dll", "driver", "CbPlain_", "");
    fixture.Write("drivers/Plain/src/PlainCode.cpp", "#include \"Base.h\"\nint Thing() { return 1; }\n");
    EXPECT(Has(fixture.Check(), 3, "drivers/Plain/src/PlainCode.cpp"));
    // A cycle that goes through an ordinary component is an error (as is the upward use that makes it).
    fixture.Ordinary("drivers/Plain", "Plain", "dll", "driver", "CbPlain_", "\"Base.lib\"");
    fixture.Linked("kernel/Base", "Base", "core", "\"Plain.dll\"");
    auto cycle = fixture.Check();
    EXPECT(std::any_of(cycle.begin(), cycle.end(), [](const RuleCheck::Violation& violation) {
        return violation.rule == 3 && violation.message.find("dependency cycle") != std::string::npos;
    }));
}

void TestLinkedShapeRules() {
    Fixture fixture("shape");
    fixture.Linked("drivers/Formats", "Formats", "driver", "");
    EXPECT(fixture.Check().empty());
    // Still required: src/, README.md with its sections, component.json fields and group/layer.
    fs::remove_all(fixture.root / "drivers/Formats/src");
    EXPECT(Has(fixture.Check(), 2, "drivers/Formats"));
    fixture.Linked("drivers/Formats", "Formats", "driver", "");
    fixture.Write("drivers/Formats/README.md", "# Formats\n## Purpose\n");
    EXPECT(Has(fixture.Check(), 2, "README.md"));
    fixture.Linked("drivers/Formats", "Formats", "subsystem", "");
    EXPECT(Has(fixture.Check(), 1, "component.json"));  // rule 1: drivers/ holds drivers
    fixture.Linked("drivers/Formats", "Formats", "driver", "", "exe");
    EXPECT(Has(fixture.Check(), 2, "component.json"));  // exe only in the shell layer
    fixture.Linked("shells/Formats", "Formats", "shell", "", "exe");
    fs::remove_all(fixture.root / "drivers");
    EXPECT(fixture.Check().empty());
    // The mark must be an object with 'target'; the old mark for code still on its way is refused.
    fixture.Component("shells/Formats", "Formats", "exe", "shell", "", "", ", \"linked\": {}");
    EXPECT(Has(fixture.Check(), 2, "shells/Formats/component.json"));
    fixture.Component("shells/Formats", "Formats", "exe", "shell", "", "", ", \"migrated\": {\"from\": [\"src/x\"]}");
    EXPECT(Has(fixture.Check(), 2, "shells/Formats/component.json"));
    // A catch-all folder is rule 1, inside src/ too, even in one named build; only an apart folder keeps its own names.
    fixture.Linked("shells/Formats", "Formats", "shell", "", "exe");
    fixture.Write("shells/Formats/include/shared/Thing.h", "int x;\n");
    EXPECT(Has(fixture.Check(), 1, "include/shared"));
    fs::remove_all(fixture.root / "shells/Formats/include/shared");
    fixture.Write("shells/Formats/src/build/engine/common/a.cpp", "int a() { return 1; }\n");
    EXPECT(Has(fixture.Check(), 1, "src/build/engine/common"));
    fixture.Component("shells/Formats", "Formats", "exe", "shell", "", "",
                      R"(, "linked": {"target": "cb_x", "apart": [{"folder": "src/build/engine", "why": "it came so"}]})");
    EXPECT(fixture.Check().empty());
}

// The SDK and the shells reach the kernel through the component that passes its exports on.
void TestDoor() {
    Fixture fixture("door");
    fixture.Ordinary("kernel/Core", "Core", "dll", "core", "CbCore_", "");
    fixture.Write("kernel/Core/include/CbCore.h", "int x;\n");
    fixture.Ordinary("sdk/Door", "Door", "dll", "sdk", "CbDoor_", "");
    fixture.Component("sdk/Door", "Door", "dll", "sdk", "CbDoor_", "\"Core.dll\"", ", \"forwards\": \"Core.dll\"");
    fixture.Ordinary("shells/Window", "Window", "exe", "shell", "", "\"Door.dll\"");
    fixture.Write("shells/Window/src/Use.cpp", "#include \"CbCore.h\"\nint Use() { return 1; }\n");
    fixture.Linked("sdk/Files", "Files", "sdk", "\"Door.dll\"");
    EXPECT(fixture.Check().empty());
    fixture.Component("shells/Window", "Window", "exe", "shell", "", "\"Core.dll\"");
    EXPECT(Has(fixture.Check(), 3, "shells/Window/component.json"));
    fixture.Component("shells/Window", "Window", "exe", "shell", "", "\"Door.dll\"");
    fixture.Component("sdk/Door", "Door", "dll", "sdk", "CbDoor_", "", ", \"forwards\": \"Core.dll\"");
    EXPECT(Has(fixture.Check(), 4, "sdk/Door/component.json"));  // it passes on a DLL it does not depend on
}

// A program with others inside it: it may use what they offer, each exists, and all their exports have ordinals of their own.
void TestParts() {
    Fixture fixture("parts");
    fixture.Ordinary("kernel/Core", "Core", "dll", "core", "CbCore_", "");
    fixture.Ordinary("shells/Judge", "Judge", "exe", "shell", "", "");
    fixture.Write("shells/Judge/include/RunJudge.hpp", "int RunJudge();\n");
    fixture.Ordinary("shells/One", "One", "exe", "shell", "CbOne_", "");
    fixture.Write("shells/One/src/Use.cpp", "#include \"RunJudge.hpp\"\nint Use() { return RunJudge(); }\n");
    EXPECT(Has(fixture.Check(), 3, "shells/One/src/Use.cpp"));
    fixture.Component("shells/One", "One", "exe", "shell", "CbOne_", "", ", \"parts\": [{\"name\": \"Core.dll\", \"base\": 0}, {\"name\": \"Judge.exe\"}]");
    EXPECT(fixture.Check().empty());
    fixture.Write("kernel/Core/component.json", "{\"name\": \"Core\", \"kind\": \"dll\", \"layer\": \"core\", \"prefix\": \"CbCore_\", \"description\": \"d\", "
                                                "\"dependencies\": [], \"exports\": [{\"name\": \"CbCore_Start\", \"ordinal\": 1}]}");
    fixture.Component("shells/One", "One", "exe", "shell", "CbOne_", "", ", \"parts\": [{\"name\": \"Core.dll\"}, {\"name\": \"Core.dll\"}, {\"name\": \"Judge.exe\"}]");
    EXPECT(Has(fixture.Check(), 4, "shells/One/component.json"));  // (two of one ordinal)
    fixture.Component("shells/One", "One", "exe", "shell", "CbOne_", "", ", \"parts\": [{\"name\": \"Gone.dll\"}, {\"name\": \"Judge.exe\"}]");
    EXPECT(Has(fixture.Check(), 3, "shells/One/component.json"));
}

// A library the programs link calls the kernel; one of the kernel's own parts does not.
void TestKernelClient() {
    Fixture fixture("client");
    fixture.Ordinary("kernel/Core", "Core", "dll", "core", "", "\"Core.Parts.lib\"");
    const std::string managers = ", \"managers\": [\"Ob\"]";
    fixture.Component("kernel/Core", "Core", "dll", "core", "", "\"Core.Parts.lib\"", managers);
    fixture.Linked("kernel/Core.Parts", "Core.Parts", "core", "");
    fixture.Linked("kernel/Core.Client", "Core.Client", "core", "\"Core.dll\"");
    EXPECT(!Has(fixture.Check(), 3, "kernel/Core.Client/component.json"));
    fixture.Linked("kernel/Core.Parts", "Core.Parts", "core", "\"Core.dll\"");
    const auto violations = fixture.Check();
    EXPECT(std::any_of(violations.begin(), violations.end(), [](const auto& violation) { return violation.rule == 3; }));
}

void TestRootFolders() {
    Fixture fixture("roots");
    for (const char* folder : {"config", "tools/tests/common", "samples", "docs", "cmake"}) {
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

void TestLinkedIndex() {
    Fixture fixture("index");
    fixture.Ordinary("kernel/Platform", "Platform", "dll", "platform", "CbPlatform_", "");
    fixture.Linked("drivers/Formats", "Formats", "driver", "\"Platform.dll\"");
    RuleCheck::Report report;
    RuleCheck::SystemModel model = RuleCheck::LoadSystem(fixture.root, report);
    std::string json = RuleCheck::BuildIndexJson(model);
    std::string markdown = RuleCheck::BuildIndexMarkdown(model);
    EXPECT(json.find("\"linked\": true") != std::string::npos);
    EXPECT(markdown.find("Linked into the program") != std::string::npos);
    EXPECT(markdown.find("| Formats.lib | `drivers/Formats` | driver | Platform.dll | 0 | 3 | 4 |") !=
           std::string::npos);
}

}  // namespace

int main() {
    TestJsonRoundTrip();
    TestStripCode();
    TestFunctionSpans();
    TestTypesAndIncludes();
    TestLinkedComponents();
    TestUnmarkedComponentIsHeldToEveryRule();
    TestUnmarkedComponentKeepsRule3();
    TestLinkedShapeRules();
    TestDoor();
    TestKernelClient();
    TestParts();
    TestRootFolders();
    TestLinkedIndex();
    if (failures != 0) {
        std::cerr << failures << " checks failed\n";
        return 1;
    }
    std::cout << "RuleCheck tests passed\n";
    return 0;
}
