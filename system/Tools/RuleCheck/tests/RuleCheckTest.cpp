// RuleCheck's tests: the JSON reader and writer, the code stripper and the structure scan the index counts lines with.
#include "Json.hpp"
#include "SourceScan.hpp"

#include <algorithm>
#include <iostream>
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

}  // namespace

int main() {
    TestJsonRoundTrip();
    TestStripCode();
    TestFunctionSpans();
    TestTypesAndIncludes();
    if (failures != 0) {
        std::cerr << failures << " checks failed\n";
        return 1;
    }
    std::cout << "RuleCheck tests passed\n";
    return 0;
}
