// Finds the functions and the types a file defines, from its stripped code (StripCode): every brace at namespace
// or type scope is classified by the text before it, the "header" of the declaration it opens.
#include "StructureScan.hpp"

#include <cctype>

namespace RuleCheck {
namespace {

bool IsIdentifierCharacter(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
}

std::string Trim(std::string_view text) {
    std::size_t first = 0;
    std::size_t last = text.size();
    while (first < last && std::isspace(static_cast<unsigned char>(text[first]))) {
        ++first;
    }
    while (last > first && std::isspace(static_cast<unsigned char>(text[last - 1]))) {
        --last;
    }
    return std::string(text.substr(first, last - first));
}

// Drops a leading `template <...>` so its `class T` is not taken for a class definition.
std::string WithoutTemplatePrefix(const std::string& header) {
    if (header.rfind("template", 0) != 0) {
        return header;
    }
    std::size_t open = header.find('<');
    if (open == std::string::npos) {
        return header;
    }
    int depth = 0;
    for (std::size_t i = open; i < header.size(); ++i) {
        depth += header[i] == '<' ? 1 : (header[i] == '>' ? -1 : 0);
        if (depth == 0) {
            return Trim(std::string_view(header).substr(i + 1));
        }
    }
    return header;
}

// The first '(' outside angle brackets: where a function's parameter list (or a call) starts.
std::size_t FindParameterList(const std::string& header) {
    int angles = 0;
    for (std::size_t i = 0; i < header.size(); ++i) {
        char c = header[i];
        if (c == '<') {
            ++angles;
        } else if (c == '>' && angles > 0) {
            --angles;
        } else if (c == '(' && angles == 0) {
            return i;
        }
    }
    return std::string::npos;
}

std::size_t FindMatchingParenthesis(const std::string& header, std::size_t open) {
    int depth = 0;
    for (std::size_t i = open; i < header.size(); ++i) {
        depth += header[i] == '(' ? 1 : (header[i] == ')' ? -1 : 0);
        if (depth == 0) {
            return i;
        }
    }
    return std::string::npos;
}

// After a parameter list, a single ':' (not '::') before the body starts a constructor's initializer list.
bool HasInitializerList(const std::string& header, std::size_t parameters) {
    std::size_t close = FindMatchingParenthesis(header, parameters);
    if (close == std::string::npos) {
        return false;
    }
    for (std::size_t i = close + 1; i < header.size(); ++i) {
        if (header[i] == ':') {
            return i + 1 >= header.size() || header[i + 1] != ':';
        }
        if (header[i] == '(' || header[i] == '{') {
            return false;
        }
    }
    return false;
}

std::string LastIdentifierBefore(const std::string& header, std::size_t end) {
    std::size_t last = end;
    while (last > 0 && std::isspace(static_cast<unsigned char>(header[last - 1]))) {
        --last;
    }
    std::size_t first = last;
    while (first > 0 && (IsIdentifierCharacter(header[first - 1]) || header[first - 1] == ':' ||
                         header[first - 1] == '~')) {
        --first;
    }
    return header.substr(first, last - first);
}

std::string FunctionName(const std::string& header, std::size_t parameters) {
    std::size_t operatorAt = header.find("operator");
    if (operatorAt != std::string::npos && operatorAt < parameters + 2) {
        std::size_t start = operatorAt;
        while (start > 0 && (IsIdentifierCharacter(header[start - 1]) || header[start - 1] == ':')) {
            --start;
        }
        return Trim(std::string_view(header).substr(start, parameters - start));
    }
    return LastIdentifierBefore(header, parameters);
}

// The name after `keyword` in `class Name : Base`: the first identifier that is not itself a keyword.
std::string TypeName(const std::string& header, std::size_t keywordEnd) {
    std::size_t i = keywordEnd;
    while (i < header.size()) {
        while (i < header.size() && !IsIdentifierCharacter(header[i])) {
            if (header[i] == ':' || header[i] == '{') {
                return "";
            }
            ++i;
        }
        std::size_t start = i;
        while (i < header.size() && IsIdentifierCharacter(header[i])) {
            ++i;
        }
        std::string word = header.substr(start, i - start);
        if (word != "class" && word != "struct" && word != "alignas" && word != "final" && !word.empty()) {
            return word;
        }
    }
    return "";
}

// Where a class, struct, union or enum keyword starts the header, the end of that keyword.
std::size_t FindTypeKeyword(const std::string& header, std::size_t limit) {
    for (const char* keyword : {"class", "struct", "union", "enum"}) {
        std::size_t at = header.find(keyword);
        std::size_t length = std::char_traits<char>::length(keyword);
        while (at != std::string::npos && at < limit) {
            bool before = at == 0 || !IsIdentifierCharacter(header[at - 1]);
            bool after = at + length >= header.size() || !IsIdentifierCharacter(header[at + length]);
            if (before && after) {
                return at + length;
            }
            at = header.find(keyword, at + 1);
        }
    }
    return std::string::npos;
}

bool HasAssignmentBefore(const std::string& header, std::size_t limit) {
    for (std::size_t i = 0; i < limit && i < header.size(); ++i) {
        if (header[i] == '=' && (i + 1 >= header.size() || header[i + 1] != '=') &&
            (i == 0 || (header[i - 1] != '=' && header[i - 1] != '!' && header[i - 1] != '<' && header[i - 1] != '>'))) {
            return true;
        }
    }
    return false;
}

char LastNonSpace(const std::string& header) {
    for (std::size_t i = header.size(); i > 0; --i) {
        if (!std::isspace(static_cast<unsigned char>(header[i - 1]))) {
            return header[i - 1];
        }
    }
    return '\0';
}

}  // namespace

BraceKind ClassifyBrace(const std::string& rawHeader, std::string& name, bool& isClass) {
    std::string header = WithoutTemplatePrefix(Trim(rawHeader));
    name.clear();
    isClass = false;
    if (header.rfind("namespace", 0) == 0 || header.rfind("inline namespace", 0) == 0) {
        name = Trim(std::string_view(header).substr(header.find("namespace") + 9));
        return BraceKind::Namespace;
    }
    if (header.rfind("extern", 0) == 0 && header.find('(') == std::string::npos) {
        return BraceKind::LinkageBlock;
    }
    std::size_t parameters = FindParameterList(header);
    std::size_t keywordEnd = FindTypeKeyword(header, parameters);
    if (keywordEnd != std::string::npos && !HasAssignmentBefore(header, keywordEnd)) {
        name = TypeName(header, keywordEnd);
        isClass = keywordEnd >= 5 && header.compare(keywordEnd - 5, 5, "class") == 0 &&
                  header.find("enum") == std::string::npos;
        return BraceKind::Type;
    }
    if (parameters == std::string::npos) {
        return BraceKind::Aggregate;
    }
    bool isOperator = header.find("operator") != std::string::npos;
    if (!isOperator && HasAssignmentBefore(header, parameters)) {
        return BraceKind::Aggregate;
    }
    if (HasInitializerList(header, parameters)) {
        char last = LastNonSpace(header);
        if (IsIdentifierCharacter(last) || last == '>') {
            return BraceKind::InitializerBrace;
        }
    }
    name = FunctionName(header, parameters);
    return BraceKind::Function;
}

bool DeclaresMemberFunction(const std::string& rawHeader) {
    std::string header = WithoutTemplatePrefix(Trim(rawHeader));
    if (header.rfind("using", 0) == 0 || header.rfind("typedef", 0) == 0 || header.rfind("friend", 0) == 0 ||
        header.rfind("static_assert", 0) == 0) {
        return false;
    }
    std::size_t parameters = FindParameterList(header);
    if (parameters == std::string::npos || HasAssignmentBefore(header, parameters)) {
        return false;
    }
    std::string name = LastIdentifierBefore(header, parameters);
    return !name.empty() && name.find("(*") == std::string::npos;
}

}  // namespace RuleCheck
