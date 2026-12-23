// SourceScan: reads a C or C++ file the way the rules need it: its lines, its #include directives, its code with
// comments, strings and preprocessor lines blanked out, and the functions and types it defines.
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace RuleCheck {

struct IncludeDirective {
    int line = 0;
    std::string target;  // what is between the quotes or angle brackets
};

struct FunctionSpan {
    std::string name;
    int firstLine = 0;  // the line of the opening brace
    int lastLine = 0;   // the line of the closing brace
    int LineCount() const { return lastLine - firstLine + 1; }
};

// A class, struct, union or enum defined at namespace scope.
struct TypeDefinition {
    std::string name;
    int line = 0;
    bool isClass = false;  // defined with the keyword class
    bool hasMemberFunctions = false;
    bool isDetail = false;  // inside an anonymous namespace or a namespace called detail
};

struct ScannedSource {
    std::string relativePath;          // from the component folder, with forward slashes: src/Object.cpp
    std::vector<std::string> lines;    // as written
    std::vector<std::string> codeLines;  // comments, string contents and preprocessor lines blanked
    std::vector<IncludeDirective> includes;
    std::vector<FunctionSpan> functions;
    std::vector<TypeDefinition> types;

    int LineCount() const { return static_cast<int>(lines.size()); }
    bool IsPublicHeader() const { return relativePath.rfind("include/", 0) == 0; }
    bool IsTest() const { return relativePath.rfind("tests/", 0) == 0; }
    // True when `word` appears in the code (not in a comment or string) as a whole identifier.
    bool CodeHasWord(std::string_view word) const;
};

// Blanks comments, the contents of string and character literals, and preprocessor lines; keeps every newline,
// so line numbers stay the same.
std::string StripCode(std::string_view text);

ScannedSource ScanSource(std::string relativePath, std::string_view text);

// The lines and #include directives alone: no code, functions or types.
ScannedSource ScanIncludes(std::string relativePath, std::string_view text);

// True when `word` appears in `text` with no identifier character on either side.
bool HasWord(std::string_view text, std::string_view word);

}  // namespace RuleCheck
