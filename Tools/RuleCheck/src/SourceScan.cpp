// ScanSource: a file's lines, includes, functions and types. The brace walk keeps a stack of what each open brace
// opened; inside a function every brace is just nesting, so only bodies at namespace or type scope are measured.
#include "SourceScan.hpp"

#include "StructureScan.hpp"

#include <algorithm>
#include <cctype>

namespace RuleCheck {
namespace {

std::vector<std::string> SplitLines(std::string_view text) {
    std::vector<std::string> lines;
    std::size_t start = 0;
    while (start < text.size()) {
        std::size_t end = text.find('\n', start);
        if (end == std::string_view::npos) {
            end = text.size();
        }
        std::string line(text.substr(start, end - start));
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        lines.push_back(std::move(line));
        start = end + 1;
    }
    return lines;
}

// A raw string's lines after its first are text the program writes: a directive there is not the file's own.
void ClearRawStringLines(std::string_view text, std::vector<std::string>& lines) {
    std::size_t line = 0;
    std::size_t counted = 0;
    for (std::size_t at = text.find("R\""); at != std::string_view::npos; at = text.find("R\"", at)) {
        const std::size_t open = text.find('(', at + 2);
        const bool isRaw = open != std::string_view::npos && open - at - 2 <= 16 &&
                           text.substr(at + 2, open - at - 2).find_first_of(" \")\\\n") == std::string_view::npos;
        if (!isRaw) {
            at += 2;
            continue;
        }
        const std::string end = ")" + std::string(text.substr(at + 2, open - at - 2)) + "\"";
        const std::size_t close = text.find(end, open);
        if (close == std::string_view::npos) {
            return;
        }
        line += static_cast<std::size_t>(std::count(text.begin() + counted, text.begin() + open, '\n'));
        const std::size_t last = line + static_cast<std::size_t>(std::count(text.begin() + open, text.begin() + close, '\n'));
        for (std::size_t i = line + 1; i <= last && i < lines.size(); ++i) {
            lines[i].clear();
        }
        line = last;
        counted = close;
        at = close + end.size();
    }
}

std::vector<IncludeDirective> FindIncludes(const std::vector<std::string>& lines) {
    std::vector<IncludeDirective> includes;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const std::string& line = lines[i];
        std::size_t hash = line.find_first_not_of(" \t");
        if (hash == std::string::npos || line[hash] != '#') {
            continue;
        }
        std::size_t word = line.find_first_not_of(" \t", hash + 1);
        if (word == std::string::npos || line.compare(word, 7, "include") != 0) {
            continue;
        }
        std::size_t open = line.find_first_of("<\"", word + 7);
        if (open == std::string::npos) {
            continue;
        }
        std::size_t close = line.find(line[open] == '<' ? '>' : '"', open + 1);
        if (close != std::string::npos) {
            includes.push_back({static_cast<int>(i + 1), line.substr(open + 1, close - open - 1)});
        }
    }
    return includes;
}

struct OpenBrace {
    BraceKind kind;
    int line;
    std::string name;
    bool detail;
    int typeIndex;  // into ScannedSource::types, for a type at namespace scope; -1 otherwise
};

class BraceWalker {
public:
    explicit BraceWalker(ScannedSource& source) : source_(source) {}

    void Run(std::string_view code) {
        for (char c : code) {
            if (c == '\n') {
                ++line_;
                header_ += ' ';
            } else if (InBody()) {
                WalkBody(c);
            } else {
                WalkScope(c);
            }
        }
    }

private:
    // Inside a function, an initializer or an initializer brace: braces only nest.
    bool InBody() const {
        for (const OpenBrace& brace : stack_) {
            if (brace.kind == BraceKind::Function || brace.kind == BraceKind::Aggregate ||
                brace.kind == BraceKind::InitializerBrace) {
                return true;
            }
        }
        return false;
    }

    void WalkBody(char c) {
        if (c == '{') {
            ++nesting_;
        } else if (c == '}' && nesting_ > 0) {
            --nesting_;
        } else if (c == '}') {
            Close();
        }
    }

    void WalkScope(char c) {
        if (c == ';') {
            if (!stack_.empty() && stack_.back().kind == BraceKind::Type && DeclaresMemberFunction(header_)) {
                MarkMemberFunction();
            }
            header_.clear();
        } else if (c == '{') {
            Open();
        } else if (c == '}') {
            Close();
        } else {
            header_ += c;
        }
    }

    bool Detail() const { return !stack_.empty() && stack_.back().detail; }

    bool AtNamespaceScope() const {
        for (const OpenBrace& brace : stack_) {
            if (brace.kind == BraceKind::Type) {
                return false;
            }
        }
        return true;
    }

    void Open() {
        std::string name;
        bool isClass = false;
        BraceKind kind = ClassifyBrace(header_, name, isClass);
        bool detail = Detail() || (kind == BraceKind::Namespace && (name.empty() || name == "detail"));
        int typeIndex = -1;
        if (kind == BraceKind::Type && AtNamespaceScope()) {
            typeIndex = static_cast<int>(source_.types.size());
            source_.types.push_back({name, line_, isClass, false, detail});
        }
        if (kind == BraceKind::Function && !stack_.empty() && stack_.back().kind == BraceKind::Type) {
            MarkMemberFunction();
        }
        stack_.push_back({kind, line_, name, detail, typeIndex});
        if (kind != BraceKind::InitializerBrace) {
            header_.clear();
        }
    }

    void Close() {
        if (stack_.empty()) {
            return;
        }
        OpenBrace brace = stack_.back();
        stack_.pop_back();
        if (brace.kind == BraceKind::Function) {
            source_.functions.push_back({brace.name, brace.line, line_});
        }
        if (brace.kind == BraceKind::InitializerBrace) {
            header_ += "{}";
        } else {
            header_.clear();
        }
    }

    void MarkMemberFunction() {
        for (auto brace = stack_.rbegin(); brace != stack_.rend(); ++brace) {
            if (brace->kind == BraceKind::Type) {
                if (brace->typeIndex >= 0) {
                    source_.types[static_cast<std::size_t>(brace->typeIndex)].hasMemberFunctions = true;
                }
                return;
            }
        }
    }

    ScannedSource& source_;
    std::vector<OpenBrace> stack_;
    std::string header_;
    int line_ = 1;
    int nesting_ = 0;
};

}  // namespace

bool HasWord(std::string_view text, std::string_view word) {
    auto isIdentifier = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
    std::size_t at = text.find(word);
    while (at != std::string_view::npos) {
        bool before = at == 0 || !isIdentifier(text[at - 1]);
        bool after = at + word.size() >= text.size() || !isIdentifier(text[at + word.size()]);
        if (before && after) {
            return true;
        }
        at = text.find(word, at + 1);
    }
    return false;
}

bool ScannedSource::CodeHasWord(std::string_view word) const {
    for (const std::string& line : codeLines) {
        if (HasWord(line, word)) {
            return true;
        }
    }
    return false;
}

ScannedSource ScanIncludes(std::string relativePath, std::string_view text) {
    ScannedSource source;
    source.relativePath = std::move(relativePath);
    source.lines = SplitLines(text);
    ClearRawStringLines(text, source.lines);
    source.includes = FindIncludes(source.lines);
    return source;
}

ScannedSource ScanSource(std::string relativePath, std::string_view text) {
    ScannedSource source = ScanIncludes(std::move(relativePath), text);
    std::string code = StripCode(text);
    source.codeLines = SplitLines(code);
    BraceWalker(source).Run(code);
    return source;
}

}  // namespace RuleCheck
