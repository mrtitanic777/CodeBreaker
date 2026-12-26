// decompile/period16.cpp -- 16-bit Windows C in the period's spelling (see period16.hpp).
#include "decompile/period16.hpp"

#include <array>
#include <utility>

namespace cb::decompile::period16 {

namespace {

// The decompiler's names and the period's for the same C type on the 16-bit target.
constexpr std::array<std::pair<std::string_view, std::string_view>, 13> kNames = {{
    {"int1", "char"},        // signed char: wcc -j makes char signed
    {"uint1", "BYTE"},       {"xunknown1", "BYTE"}, {"undefined", "BYTE"}, {"undefined1", "BYTE"},
    {"int2", "int"},         // short: int is 16 bits
    {"uint2", "WORD"},       {"xunknown2", "WORD"}, {"undefined2", "WORD"},
    {"int4", "LONG"},        {"uint4", "DWORD"},    {"xunknown4", "DWORD"}, {"undefined4", "DWORD"},
}};

constexpr std::string_view kPeriodTypes =
    "#ifndef _INC_WINDOWS\n"
    "typedef unsigned char BYTE; typedef unsigned short WORD; typedef unsigned long DWORD; typedef long LONG;\n"
    "#endif\n"
    "/* two words as one long, two bytes as one word: each the very expression the decompiler's CONCAT22 / CONCAT11 is (an unsigned\n"
    "   value, where the SDK's MAKELONG is a LONG) */\n"
    "#ifndef MAKELONG\n#define MAKELONG(lo, hi) ((DWORD)(((DWORD)(WORD)(hi) << 16) | (WORD)(lo)))\n#endif\n"
    "#ifndef MAKEWORD\n#define MAKEWORD(lo, hi) ((WORD)(((WORD)(BYTE)(hi) << 8) | (BYTE)(lo)))\n#endif\n";

bool p16_start(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
bool p16_char(char c) { return p16_start(c) || (c >= '0' && c <= '9'); }

// A cast to a near pointer right before two words joined as one address, `(s_X **)CONCAT22(ss, &local)`, drops the segment: the pointer is far. (DDEML's
// 2:5580 hands its callback a record on its stack; the callback was given the offset alone, and Control Panel stopped)
void p16_far_cast(std::string& out) {
    if (!out.ends_with("*)")) return;
    const std::size_t star = out.size() - 2, open = out.rfind('(');
    if (open == std::string::npos || open + 1 >= star || !p16_start(out[open + 1])) return;
    const std::string_view type(out.data() + open + 1, star - open - 1);
    if (type.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_ *") != std::string_view::npos) return;
    const std::string_view held = type.substr(0, type.find_last_not_of(' ') + 1);
    if (held.ends_with("__far") || held.ends_with("__near32") || held.ends_with("__near") || held.ends_with("__based")) return;   // (says which it is)
    out.insert(star, type.ends_with(' ') ? "__far " : " __far ");
}

// The decompiler's CONCAT22(hi, lo) / CONCAT11(hi, lo) as the period's MAKELONG(lo, hi) / MAKEWORD(lo, hi): the same expression,
// its two arguments in the SDK's order. Nested ones too.
std::string p16_calls(std::string_view c) {
    std::string out;
    std::size_t i = 0;
    while (i < c.size()) {
        const bool word_start = i == 0 || !p16_char(c[i - 1]);
        const bool c22 = word_start && c.compare(i, 9, "CONCAT22(") == 0, c11 = word_start && c.compare(i, 9, "CONCAT11(") == 0;
        if (!c22 && !c11) {
            out += c[i++];
            continue;
        }
        // its two arguments: to the comma and the parenthesis at its own depth
        std::size_t j = i + 9, comma = std::string_view::npos;
        int depth = 0;
        for (; j < c.size(); ++j) {
            const char ch = c[j];
            if (ch == '"' || ch == '\'') {
                const char q = ch;
                for (++j; j < c.size() && c[j] != q; j += c[j] == '\\' ? 2 : 1) {}
                continue;
            }
            if (ch == '(') ++depth;
            else if (ch == ')') {
                if (depth == 0) break;
                --depth;
            } else if (ch == ',' && depth == 0 && comma == std::string_view::npos) comma = j;
        }
        if (j >= c.size() || comma == std::string_view::npos) {   // (not a call it can read: as it is)
            out += c[i++];
            continue;
        }
        const std::string hi = p16_calls(c.substr(i + 9, comma - i - 9)), lo = p16_calls(c.substr(comma + 1, j - comma - 1));
        const std::size_t lead = lo.find_first_not_of(' ');
        if (c22) p16_far_cast(out);
        out += std::string(c22 ? "MAKELONG(" : "MAKEWORD(") + (lead == std::string::npos ? lo : lo.substr(lead)) + "," + hi + ")";
        i = j + 1;
    }
    return out;
}

}  // namespace

std::string_view period_name(std::string_view n) {
    for (const auto& [from, to] : kNames)
        if (from == n) return to;
    return {};
}

std::string text(std::string_view original) {
    const std::string called = p16_calls(original);
    const std::string_view c = called;
    std::string out;
    out.reserve(c.size());
    std::size_t i = 0;
    while (i < c.size()) {
        const char ch = c[i];
        if (ch == '"' || ch == '\'') {   // (a literal as it is)
            const std::size_t from = i++;
            while (i < c.size() && c[i] != ch && c[i] != '\n') i += c[i] == '\\' ? 2 : 1;
            i = std::min(i + 1, c.size());
            out.append(c.substr(from, i - from));
            continue;
        }
        if (!p16_start(ch) || (i > 0 && p16_char(c[i - 1]))) {
            out += ch;
            ++i;
            continue;
        }
        std::size_t e = i + 1;
        while (e < c.size() && p16_char(c[e])) ++e;
        const std::string_view word = c.substr(i, e - i);
        const std::string_view to = period_name(word);
        out.append(to.empty() ? word : to);
        i = e;
    }
    return out;
}

std::string header(std::string_view h) {
    // the typedef statements that name one of the decompiler's types: dropped (`typedef short int2;`), the rest kept as they are
    std::string kept;
    kept.reserve(h.size());
    std::size_t i = 0;
    while (i < h.size()) {
        const bool at_statement = i == 0 || h[i - 1] == '\n' || h[i - 1] == ' ' || h[i - 1] == ';';
        if (at_statement && h.compare(i, 8, "typedef ") == 0) {
            const std::size_t end = h.find(';', i);
            if (end != std::string_view::npos) {
                const std::string_view statement = h.substr(i, end - i);
                std::size_t s = statement.size();
                while (s > 0 && p16_char(statement[s - 1])) --s;
                if (!period_name(statement.substr(s)).empty()) {
                    i = end + 1;
                    while (i < h.size() && h[i] == ' ') ++i;
                    continue;
                }
            }
        }
        kept += h[i++];
    }
    return std::string(kPeriodTypes) + text(kept);
}

}  // namespace cb::decompile::period16
