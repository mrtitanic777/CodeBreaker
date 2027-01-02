// decompile/c_text_variadic.cpp -- functions of the System V convention that take any number of arguments (see c_text_internal.hpp).
//
// `printf` and its like begin by storing every register an argument may be in, and keep where they are in a `va_list`: where in the stored registers the
// next one is (`0x3000000008`: the integer ones from the second on, the floating-point ones from 48 on), where on the stack the next one is, and where the
// registers are stored. The decompiler shows that as it is, with the registers as variables nothing sets (`in_RSI`). In C it is one `va_start`.
//
// No compiler for Windows has a `va_start` for this convention. So the registers the arguments may be in are parameters of the function, behind one name
// (`SYSV_REST_1`: all but the first integer one), and sysv_va_start stores them (c_text_x64.cpp writes both into the header). Declared without its parameters, it
// is called as one that takes any number of them: the same registers, and AL the number of floating-point ones.
//
// In Windows' convention they are one after another in memory, and C's own `...` and `va_start` are what the function was written with.
#include <algorithm>
#include <array>
#include <format>
#include <optional>
#include <regex>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "core/text.hpp"
#include "decompile/c_text_internal.hpp"

namespace cb::decompile::c_text::internal {
namespace {

constexpr std::string_view kAbove = "xStack0000000000000008";   // the first argument on the stack, by the decompiler's name
constexpr int kFloatingAt = 48;                                  // where in the stored registers the floating-point ones begin, 16 bytes each

// Which of the stored registers `in_RSI`, `in_XMM0_Qa` is: where it is among them. Nothing for another name.
std::optional<int> stored_at(std::string_view name) {
    static constexpr std::array<std::array<std::string_view, 5>, 6> kIntegers = {{{"RDI", "EDI", "DI", "DIL", ""}, {"RSI", "ESI", "SI", "SIL", ""}, {"RDX", "EDX", "DX", "DL", ""},
                                                                                  {"RCX", "ECX", "CX", "CL", ""}, {"R8", "R8D", "R8W", "R8B", ""}, {"R9", "R9D", "R9W", "R9B", ""}}};
    if (!name.starts_with("in_")) return std::nullopt;
    name.remove_prefix(3);
    for (std::size_t k = 0; k < kIntegers.size(); ++k)
        if (std::ranges::find(kIntegers[k], name) != kIntegers[k].end()) return static_cast<int>(8 * k);
    if (name.size() == 7 && name.starts_with("XMM") && name[3] >= '0' && name[3] <= '7' && (name.ends_with("_Qa") || name.ends_with("_Da"))) return kFloatingAt + 16 * (name[3] - '0');
    return std::nullopt;
}

std::size_t times(const std::string& text, const std::string& word) {
    const std::regex whole("\\b" + word + "\\b");
    return static_cast<std::size_t>(std::distance(std::sregex_iterator(text.begin(), text.end(), whole), std::sregex_iterator()));
}

}  // namespace

std::string variadic_body(const std::string& text) {
    static const std::regex heading(R"((\w+)\s*,\s*(\.\.\.)\)\s*\{\n)");
    std::smatch head;
    if (!std::regex_search(text, head, heading)) return text;
    const std::size_t begin = static_cast<std::size_t>(head.position() + head.length());
    const std::size_t open = text.rfind('(', static_cast<std::size_t>(head.position()));
    if (open == std::string::npos) return text;
    const std::string named = text.substr(open, static_cast<std::size_t>(head.position(2)) - open);   // `(int8 param_1,`
    const auto count = std::ranges::count(named, ',');
    if (count > 6 || named.find("float") != std::string::npos) return text;   // (some on the stack, or in a floating-point register: not seen yet)
    const std::string started = std::format("  sysv_va_start(va_args,{});", count);
    std::vector<std::string> declared, body;
    bool declarations = true;
    for (const std::string_view line : text::split(std::string_view(text).substr(begin), '\n')) {
        if (declarations && text::trim(line).empty()) {
            declarations = false;
            continue;
        }
        (declarations ? declared : body).emplace_back(line);
    }
    if (declarations) return text;   // (none: it reads none of them)

    // what the decompiler calls the registers, and the stack's first argument
    static const std::regex variable(R"(^\s*(\w[\w ]*?)\s*\**\s*\b(\w+)\s*(?:\[\d+\])?;\s*$)");
    struct Register {
        std::string name, type;
        int at = 0;
    };
    std::vector<Register> registers;
    bool counted = false, above = false;   // it reads AL, or where the stack's first one is
    for (const std::string& line : declared) {
        std::smatch m;
        if (!std::regex_match(line, m, variable)) continue;
        if (const auto at = stored_at(m[2].str())) registers.push_back({m[2].str(), m[1].str(), *at});
        counted = counted || m[2].str() == "in_AL";
        above = above || m[2].str() == kAbove;
    }
    if (registers.empty() && !counted && !above) return text;
    const auto declares = [](const std::string& line, const std::string& name) { return std::regex_search(line, std::regex("\\b" + name + "\\s*(?:\\[\\d+\\])?;")); };
    const auto put_together = [&](std::vector<std::string> first) {
        std::string out = text.substr(0, static_cast<std::size_t>(head.position(2))) + std::format(" SYSV_REST_{})\n\n{{\n", count) + text::join(declared, "\n") + "\n  \n";
        for (const std::string& line : first) out += line + "\n";
        return out + text::join(body, "\n");
    };

    // The whole of it a `va_start`: each register only stored, where nothing else looks, and the list's three parts set once.
    static const std::regex start(R"(^\s*(\w+) = 0x30000000[0-3][08];\s*$)"), to_above("^\\s*(\\w+) = (?:\\([^()]*\\))?&" + std::string(kAbove) + ";\\s*$"),
        plain(R"(^\s*(\w+) = (?:\([^()]*\))?&?(\w+);\s*$)");
    const std::string all = text::join(body, "\n");
    std::string list, overflow, saved, stored;
    std::set<std::size_t> gone;
    bool whole = std::ranges::all_of(registers, [&](const Register& r) { return times(all, r.name) == 1; });
    for (std::size_t n = 0; n < body.size(); ++n) {
        std::smatch m;
        if (body[n].find("in_AL") != std::string::npos) {   // `if (in_AL != '\0') { ... }`: the floating-point ones
            whole = whole && body[n].find("if (in_AL != ") != std::string::npos && body[n].ends_with("{");
            gone.insert(n);
            for (++n; whole && n < body.size() && text::trim(body[n]) != "}"; ++n) {
                whole = std::regex_match(body[n], m, plain) && stored_at(m[2].str()) && times(all, m[1].str()) == 1;
                gone.insert(n);
            }
            gone.insert(n);
        } else if (std::regex_match(body[n], m, start)) {
            whole = whole && list.empty();
            list = m[1].str();
            gone.insert(n);
        } else if (std::regex_match(body[n], m, to_above)) {
            whole = whole && overflow.empty() && times(all, m[1].str()) == 1;
            overflow = m[1].str();
            gone.insert(n);
        } else if (std::regex_match(body[n], m, plain) && stored_at(m[2].str())) {
            whole = whole && times(all, m[1].str()) == 1;
            gone.insert(n);
        }
    }
    const std::optional<std::int64_t> list_at = stack_place(list), overflow_at = stack_place(overflow);
    whole = whole && list_at && overflow_at && *overflow_at == *list_at + 8;
    for (std::size_t n = 0; whole && n < body.size(); ++n) {   // (the third part, where the registers are: eight bytes on)
        std::smatch m;
        if (gone.contains(n) || !std::regex_match(body[n], m, plain)) continue;
        const std::optional<std::int64_t> at = stack_place(m[1].str());
        if (!at || *at != *list_at + 16) continue;
        whole = saved.empty() && times(all, m[1].str()) == 1 && times(all, m[2].str()) == 1;
        saved = m[1].str(), stored = m[2].str();
        gone.insert(n);
    }
    if (whole && !saved.empty()) {
        const std::regex address("&" + list + "\\b");   // (the list is only handed on)
        whole = static_cast<std::size_t>(std::distance(std::sregex_iterator(all.begin(), all.end(), address), std::sregex_iterator())) == times(all, list) - 1;
        if (whole) {
            const std::size_t first = *gone.begin();
            std::vector<std::string> left;
            for (std::size_t n = 0; n < body.size(); ++n) {
                if (n == first) left.push_back(started);
                if (!gone.contains(n)) left.push_back(std::regex_replace(body[n], address, "&va_args"));
            }
            body = std::move(left);
            const std::string rest = text::join(body, "\n");
            std::erase_if(declared, [&](const std::string& line) {
                std::smatch m;
                return std::regex_match(line, m, variable) && times(rest, m[2].str()) == 0 && (m[2].str().starts_with("in_") || m[2].str().find("Stack") != std::string::npos);
            });
            declared.emplace_back("  sysv_va_list va_args;");
            return put_together({});
        }
    }

    // Else each register as `va_start` stored it, and the stack's first one where it says that is.
    std::vector<std::string> first = {started};
    if (counted) first.emplace_back("  in_AL = 1;");
    for (const Register& r : registers) first.push_back(std::format("  {} = *({} *)((uint1 *)va_args->reg_save_area + {});", r.name, r.type, r.at));
    if (above) {
        std::erase_if(declared, [&](const std::string& line) { return declares(line, std::string(kAbove)); });
        for (std::string& line : body)
            line = std::regex_replace(std::regex_replace(line, std::regex("&" + std::string(kAbove) + "\\b"), "((uint1 *)va_args->overflow_arg_area)"),
                                      std::regex("\\b" + std::string(kAbove) + "\\b"), "(*(uint8 *)va_args->overflow_arg_area)");
    }
    declared.emplace_back("  sysv_va_list va_args;");
    return put_together(first);
}

// Windows' convention: the registers after the named arguments are stored in the room the caller keeps for them, right below its stack arguments, and the list is
// where the first of them is (`xStackX_20 = in_R9; ... g(&xStackX_20);`).
std::string windows_variadic_body(const std::string& text, int named) {
    static const std::regex heading(R"((\w+)\s*,\s*(\.\.\.)\)\s*\{\n)");
    std::smatch head;
    if (named < 1 || named > 3 || !std::regex_search(text, head, heading)) return text;
    const std::string last = head[1].str();
    const std::size_t begin = static_cast<std::size_t>(head.position() + head.length());
    std::vector<std::string> lines;
    for (const std::string_view line : text::split(std::string_view(text).substr(begin), '\n')) lines.emplace_back(line);
    const auto blank = std::ranges::find_if(lines, [](const std::string& l) { return text::trim(l).empty(); });
    if (blank == lines.end()) return text;
    // what of the variables is where an argument after the named ones is: how many bytes from the first
    const auto away = [&](const std::string& name) -> std::optional<int> {
        static const std::regex on_stack(R"(^\w*StackX_([0-9a-f]+)$)"), above(R"(^in_stack_([0-9a-f]{8,16})$)"), floating(R"(^in_XMM([0-3])_\w+$)");
        static constexpr std::array<std::array<std::string_view, 4>, 4> kRegister = {{{"in_RCX", "in_ECX", "in_CX", "in_CL"}, {"in_RDX", "in_EDX", "in_DX", "in_DL"},
                                                                                      {"in_R8", "in_R8D", "in_R8W", "in_R8B"}, {"in_R9", "in_R9D", "in_R9W", "in_R9B"}}};
        std::smatch m;
        std::optional<int> at;
        if (std::regex_match(name, m, on_stack) || std::regex_match(name, m, above)) at = text::parse_int<int>(m[1].str(), 16);
        else if (std::regex_match(name, m, floating)) at = 8 + 8 * text::parse_int<int>(m[1].str()).value_or(0);
        for (std::size_t k = 0; k < kRegister.size(); ++k)
            if (std::ranges::find(kRegister[k], name) != kRegister[k].end()) at = static_cast<int>(8 + 8 * k);
        return at && *at >= 8 + 8 * named ? std::optional(*at - 8 - 8 * named) : std::nullopt;
    };
    static const std::regex variable(R"(^\s*(\w[\w ]*?\s*\**)\s*\b(\w+)\s*(\[\d+\])?;\s*$)");
    std::vector<std::string> declared;
    std::string body = text::join(std::vector<std::string>(blank + 1, lines.end()), "\n");
    // (each stored in its own place: va_start's work)
    static const std::regex stored(R"(\n *(\w+) = (?:\([\w *]+\))?(\w+);(?=\n|$))");
    std::string kept;
    std::size_t from = 0;
    const std::string with = "\n" + body;
    for (auto s = std::sregex_iterator(with.begin(), with.end(), stored); s != std::sregex_iterator(); ++s) {
        if (!away((*s)[1].str()) || away((*s)[2].str()) != away((*s)[1].str())) continue;
        kept.append(with, from, static_cast<std::size_t>(s->position()) - from);
        from = static_cast<std::size_t>(s->position() + s->length());
    }
    body = kept.append(with, from, std::string::npos).substr(1);
    bool any = false;
    for (auto l = lines.begin(); l != blank; ++l) {
        std::smatch m;
        const std::optional<int> at = std::regex_match(*l, m, variable) ? away(m[2].str()) : std::nullopt;
        if (!at) {
            declared.push_back(*l);
            continue;
        }
        any = true;
        const std::string name = m[2].str(), type(text::trim(m[1].str())), where = *at == 0 ? "va_args" : std::format("(va_args + {})", *at);
        const bool array = m[3].matched;
        body = std::regex_replace(body, std::regex("&" + name + "\\b"), std::format("(({} *){})", type, where));
        body = std::regex_replace(body, std::regex("\\b" + name + "\\b"), array ? std::format("(({} *){})", type, where) : std::format("(*({} *){})", type, where));
    }
    if (!any) return text;
    declared.emplace_back("  char *va_args;");
    return text.substr(0, begin) + text::join(declared, "\n") + "\n  \n  win64_va_start(va_args," + last + ");\n" + body;
}

}  // namespace cb::decompile::c_text::internal
