// decompile/c_text_x64_source.cpp -- a 64-bit C program's functions and the header they need, as source to read and build (see c_text.hpp).
//
// The functions are compiled and judged one at a time against one header (c_text_x64.cpp). The source is the same text and the same header, so that it
// compiles as it was judged, but for one thing: to be judged, a function that returns nothing is written to return what it leaves in RAX. Here it is
// `void` again, unless a caller takes that value.
#include <algorithm>
#include <cctype>
#include <map>
#include <optional>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

#include "core/text.hpp"
#include "decompile/c_text.hpp"

namespace cb::decompile::c_text {

namespace {

bool name_char(char c) { return c == '_' || std::isalnum(static_cast<unsigned char>(c)) != 0; }

// Whether what stands before a call says that it is a statement of its own.
bool begins_statement(std::string_view before) {
    while (!before.empty() && std::isspace(static_cast<unsigned char>(before.back())) != 0) before.remove_suffix(1);
    if (before.empty()) return true;
    const char last = before.back();
    if (last == ';' || last == '{' || last == '}' || last == ':') return true;
    if (!before.ends_with("else")) return before.ends_with("*/");
    return before.size() == 4 || !name_char(before[before.size() - 5]);
}

// The names of `silent` that `text` uses as more than a statement: their value taken, or their address.
void values_taken(std::string_view text, const std::set<std::string>& silent, std::set<std::string>& taken) {
    for (std::size_t k = 0; k < text.size();) {
        if (!name_char(text[k])) {
            ++k;
            continue;
        }
        std::size_t end = k;
        while (end < text.size() && name_char(text[end])) ++end;
        const std::string name(text.substr(k, end - k));
        if (silent.contains(name) && !(end < text.size() && text[end] == '(' && begins_statement(text.substr(0, k)))) taken.insert(name);
        k = end;
    }
}

// How many arguments the list that opens at `open` has; none where it does not close.
std::optional<std::size_t> arguments_at(std::string_view text, std::size_t open) {
    std::size_t commas = 0, depth = 0;
    bool any = false;
    for (std::size_t k = open; k < text.size(); ++k) {
        const char c = text[k];
        if (c == '"' || c == '\'') {
            any = true;
            for (++k; k < text.size() && text[k] != c; ++k)
                if (text[k] == '\\') ++k;
        } else if (c == '(' || c == '[' || c == '{') {
            any = any || depth != 0;
            ++depth;
        } else if (c == ')' || c == ']' || c == '}') {
            if (--depth == 0) return any ? commas + 1 : 0;
        } else if (c == ',' && depth == 1) {
            ++commas;
        } else if (std::isspace(static_cast<unsigned char>(c)) == 0) {
            any = true;
        }
    }
    return std::nullopt;
}

struct DefinedAs {
    std::string result;      // the type it returns, as it is written
    std::size_t count = 0;   // ... and its parameters
};

// The calls in `text` that pass another number of arguments than the function takes, made through its address as a function of any arguments. Apart, each
// function is compiled with `f()` declared; in one file the definition above a call says more, and C holds the call to it.
std::string with_its_arguments(const std::string& text, const std::map<std::string, DefinedAs>& headings) {
    std::string out;
    std::size_t done = 0;
    for (std::size_t k = std::min(text.size(), text.find('{')); k < text.size();) {
        if (text[k] == '"') {
            for (++k; k < text.size() && text[k] != '"'; ++k)
                if (text[k] == '\\') ++k;
            ++k;
            continue;
        }
        if (!name_char(text[k])) {
            ++k;
            continue;
        }
        std::size_t end = k;
        while (end < text.size() && name_char(text[end])) ++end;
        if (end < text.size() && text[end] == '(')
            if (const auto it = headings.find(text.substr(k, end - k)); it != headings.end())
                if (const auto given = arguments_at(text, end); given && *given != it->second.count) {
                    out += text.substr(done, k - done) + "((" + it->second.result + " (*)())" + it->first + ")";
                    done = end;
                }
        k = end;
    }
    return out + text.substr(done);
}

}  // namespace

std::string system_call_procedure(const std::string& name, ByteView code) {
    // mov r10, rcx / mov eax, N / syscall / ret
    if (code.size() < 11 || code[3] != 0xB8 || code[8] != 0x0F || code[9] != 0x05 || code[10] != 0xC3) return {};
    const bool masm = code[0] == 0x4C && code[1] == 0x8B && code[2] == 0xD1, other = code[0] == 0x49 && code[1] == 0x89 && code[2] == 0xCA;
    if (!masm && !other) return {};
    const std::uint32_t number = static_cast<std::uint32_t>(code[4] | code[5] << 8 | code[6] << 16) | static_cast<std::uint32_t>(code[7]) << 24;
    // (the processor has two forms of the first instruction: ml64 writes the one, other assemblers the other)
    return name + " PROC\n    " + (masm ? "mov r10, rcx" : "db 049h, 089h, 0CAh    ; mov r10, rcx") + "\n    mov eax, " + std::to_string(number) + "\n    syscall\n    ret\n" + name + " ENDP\n";
}

SourceX64 source_x64(const ModuleX64& module, const OrderedMap<std::string, std::string>& decompiled, const std::vector<std::string>& order) {
    SourceX64 out;
    out.header = module.made.header();
    out.texts = module.made.texts();
    const auto heading = [](const std::string& name) { return "uint8 " + name + "("; };
    std::set<std::string> taken;
    for (const auto& [name, text] : out.texts) {
        std::string_view body = text;   // (from its brace on: a heading is no use of the name)
        body.remove_prefix(std::min(body.size(), body.find('{')));
        values_taken(body, module.novalue, taken);
    }
    std::set<std::string> declared;   // the headings of the functions that are `void` again
    for (const std::string& name : module.novalue) {
        std::string* text = out.texts.find(name);
        if (text == nullptr || taken.contains(name)) continue;
        const std::size_t at = text->find(heading(name));
        if (at == std::string::npos) continue;
        text->replace(at, 5, "void");
        declared.insert(heading(name) + ");");
    }
    std::string header;
    header.reserve(out.header.size());
    for (const std::string_view line : text::lines(out.header)) {
        if (declared.contains(std::string(line))) header += "void" + std::string(line.substr(5));
        else header += line;
        header += '\n';
    }
    out.header = std::move(header);
    std::map<std::string, DefinedAs> headings;
    for (const auto& [name, text] : out.texts) {
        const std::size_t at = text.find(name + "("), brace = text.find('{');
        if (at == std::string::npos || at == 0 || brace == std::string::npos || at > brace) continue;
        const std::size_t line = text.rfind('\n', at);   // (what stands above it is a note of the decompiler's)
        const std::size_t first = line == std::string::npos ? 0 : line + 1, open = at + name.size(), close = text.rfind(')', brace);
        const auto count = arguments_at(text, open);
        if (!count || close == std::string::npos || close < open) continue;
        const bool none = text::trim(std::string_view(text).substr(open + 1, close - open - 1)) == "void";
        headings[name] = {std::string(text::trim(std::string_view(text).substr(first, at - first))), none ? 0 : *count};
    }
    for (auto& [name, text] : out.texts) text = with_its_arguments(text, headings);
    for (const std::string& name : order) {
        if (out.texts.find(name) == nullptr) {
            const std::string* text = decompiled.find(name);
            if (text == nullptr) continue;
            out.texts.insert_or_assign(name, *text);
            out.left.insert(name);
        }
        out.order.push_back(name);
    }
    return out;
}

}  // namespace cb::decompile::c_text
