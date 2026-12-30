#include "build/masm/words.hpp"

#include <algorithm>
#include <cctype>

namespace cb::build::own_masm {

char small_letter(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }
bool starts_name(char c) { return (small_letter(c) >= 'a' && small_letter(c) <= 'z') || c == '_' || c == '@' || c == '$' || c == '?'; }
bool is_in_name(char c) { return starts_name(c) || (c >= '0' && c <= '9'); }
bool is_blank(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\f' || c == '\x1A'; }

std::string in_small(std::string_view s) {
    std::string out(s);
    std::ranges::transform(out, out.begin(), small_letter);
    return out;
}

std::string in_capitals(std::string_view s) {
    std::string out(s);
    for (char& c : out)
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    return out;
}

bool same_name(std::string_view a, std::string_view b) {
    return std::ranges::equal(a, b, [](char x, char y) { return small_letter(x) == small_letter(y); });
}

std::string_view trimmed(std::string_view s) {
    while (!s.empty() && is_blank(s.front())) s.remove_prefix(1);
    while (!s.empty() && is_blank(s.back())) s.remove_suffix(1);
    return s;
}

std::size_t end_of_quoted(std::string_view line, std::size_t at) {
    const char quote = line[at];
    for (std::size_t i = at + 1; i < line.size(); ++i) {
        if (line[i] != quote) continue;
        if (i + 1 < line.size() && line[i + 1] == quote) ++i;
        else return i + 1;
    }
    return line.size();
}

std::size_t end_of_literal(std::string_view line, std::size_t at) {
    int depth = 0;
    for (std::size_t i = at; i < line.size(); ++i) {
        if (line[i] == '!') ++i;
        else if (line[i] == '<') ++depth;
        else if (line[i] == '>' && --depth == 0) return i + 1;
        else if (line[i] == '"' || line[i] == '\'') {
            // (an apostrophe alone is a character like others)
            const std::size_t end = end_of_quoted(line, i);
            if (line[end - 1] == line[i] && end - 1 != i) i = end - 1;
        }
    }
    return std::string_view::npos;
}

std::string_view without_comment(std::string_view line) {
    for (std::size_t i = 0; i < line.size(); ++i) {
        if (line[i] == ';') return line.substr(0, i);
        if (line[i] == '!' && i + 1 < line.size() && line[i + 1] != '=') ++i;
        else if (line[i] == '"' || line[i] == '\'') i = end_of_quoted(line, i) - 1;
        else if (line[i] == '<') {
            const std::size_t end = end_of_literal(line, i);
            if (end != std::string_view::npos && line.substr(i, end - i).find(';') != std::string_view::npos) i = end - 1;
        }
    }
    return line;
}

std::string text_of_literal(std::string_view inside) {
    std::string out;
    for (std::size_t i = 0; i < inside.size(); ++i) {
        if (inside[i] == '!' && i + 1 < inside.size()) ++i;
        out += inside[i];
    }
    return out;
}

namespace {

// 1.5, 1.5E+3, 2.
std::size_t end_of_number(std::string_view line, std::size_t at, bool& is_real) {
    std::size_t i = at;
    const auto digits = [&] {
        while (i < line.size() && line[i] >= '0' && line[i] <= '9') ++i;
    };
    digits();
    if (i < line.size() && line[i] == '.' && (i + 1 == line.size() || !starts_name(line[i + 1]) || small_letter(line[i + 1]) == 'e')) {
        is_real = true;
        ++i;
        digits();
        if (i < line.size() && small_letter(line[i]) == 'e') {
            ++i;
            if (i < line.size() && (line[i] == '+' || line[i] == '-')) ++i;
            digits();
        }
        return i;
    }
    while (i < line.size() && is_in_name(line[i])) ++i;
    return i;
}

}  // namespace

std::vector<Word> words_of(std::string_view line) {
    std::vector<Word> out;
    bool may_be_directive = true;
    for (std::size_t i = 0; i < line.size();) {
        const char c = line[i];
        if (is_blank(c)) {
            ++i;
            continue;
        }
        Word w;
        w.at = i;
        if (starts_name(c) || (c == '.' && i + 1 < line.size() && is_in_name(line[i + 1]) && may_be_directive)) {
            w.kind = Word::Kind::Name;
            ++i;
            while (i < line.size() && is_in_name(line[i])) ++i;
            w.text = line.substr(w.at, i - w.at);
            w.small = in_small(w.text);
        } else if (c >= '0' && c <= '9') {
            bool is_real = false;
            i = end_of_number(line, i, is_real);
            w.text = line.substr(w.at, i - w.at);
            // (3F800000r is a number's bits)
            w.kind = is_real || (w.text.size() >= 8 && small_letter(w.text.back()) == 'r') ? Word::Kind::Real : Word::Kind::Number;
        } else if (c == '"' || c == '\'') {
            w.kind = Word::Kind::Text;
            i = end_of_quoted(line, i);
            if (i - w.at < 2 || line[i - 1] != c) throw Fault{2046, ""};
            for (std::size_t k = w.at + 1; k + 1 < i; ++k) {
                w.text += line[k];
                if (line[k] == c) ++k;
            }
        } else {
            w.kind = Word::Kind::Mark;
            const std::string_view two = line.substr(i, 2);
            const bool is_two = two == "==" || two == "!=" || two == "<=" || two == ">=" || two == "&&" || two == "||" || two == "::";
            w.text = is_two ? std::string(two) : std::string(1, c);
            i += w.text.size();
        }
        w.end = i;
        may_be_directive = w.kind == Word::Kind::Mark && w.text == ":";
        if (w.kind == Word::Kind::Name && (w.small == ".break" || w.small == ".continue")) may_be_directive = true;
        out.push_back(std::move(w));
    }
    Word last;
    last.at = last.end = line.size();
    out.push_back(last);
    return out;
}

std::optional<std::int64_t> number_of(std::string_view text, int radix) {
    if (text.empty()) return std::nullopt;
    const auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : small_letter(c) >= 'a' && small_letter(c) <= 'z' ? small_letter(c) - 'a' + 10 : 99; };
    int base = radix;
    if (digit(text.back()) >= radix) {
        switch (small_letter(text.back())) {
        case 'h': base = 16; break;
        case 'b': case 'y': base = 2; break;
        case 'o': case 'q': base = 8; break;
        case 'd': case 't': base = 10; break;
        default: return std::nullopt;
        }
        text.remove_suffix(1);
    }
    std::uint64_t value = 0;
    for (const char c : text) {
        if (digit(c) >= base) return std::nullopt;
        value = value * static_cast<std::uint64_t>(base) + static_cast<std::uint64_t>(digit(c));
    }
    return text.empty() ? std::nullopt : std::optional(static_cast<std::int64_t>(value));
}

std::string in_radix(std::int64_t number, int radix) {
    const bool is_negative = number < 0;
    std::uint64_t n = is_negative ? 0 - static_cast<std::uint64_t>(number) : static_cast<std::uint64_t>(number);
    std::string out;
    do {
        out += "0123456789ABCDEF"[n % static_cast<unsigned>(radix)];
        n /= static_cast<unsigned>(radix);
    } while (n != 0);
    if (out.back() > '9') out += '0';
    if (is_negative) out += '-';
    std::ranges::reverse(out);
    return out;
}

}  // namespace cb::build::own_masm
