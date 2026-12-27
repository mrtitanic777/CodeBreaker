// cb-unity: alone
// translate/frontends/swift/lexer.cpp -- see lexer.hpp.
#include "translate/frontends/swift/lexer.hpp"

#include <algorithm>
#include <charconv>

#include "core/error.hpp"

namespace cb::translate::frontends::swift {

void syntax_error(std::string_view file, Position at, const std::string& message) { throw ParseError(file, at.line, at.column, message); }

namespace {

bool letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || static_cast<unsigned char>(c) >= 0x80; }
bool digit(char c) { return c >= '0' && c <= '9'; }
bool operator_char(char c) { return std::string_view("/=-+!*%<>&|^~?").find(c) != std::string_view::npos; }
bool space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\0'; }

void append_utf8(std::string& out, std::uint32_t code) {
    if (code < 0x80) out += static_cast<char>(code);
    else if (code < 0x800) {
        out += static_cast<char>(0xC0 | (code >> 6));
        out += static_cast<char>(0x80 | (code & 0x3F));
    } else if (code < 0x10000) {
        out += static_cast<char>(0xE0 | (code >> 12));
        out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (code & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (code >> 18));
        out += static_cast<char>(0x80 | ((code >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (code & 0x3F));
    }
}

class Lexer {
public:
    Lexer(std::string_view source, std::string_view file) : s_(source), file_(file) {}

    // up to the end of the source, or to the `)` that closes an interpolation (which is not taken)
    std::vector<Token> run(bool interpolation) {
        std::vector<Token> out;
        int depth = 0;
        bool new_line = true;
        for (;;) {
            const bool line_passed = skip();
            new_line = new_line || line_passed;
            if (i_ >= s_.size()) {
                if (interpolation) fail("the \\( of a string is not closed");
                break;
            }
            if (interpolation && depth == 0 && s_[i_] == ')') break;
            Token t = next();
            t.on_new_line = new_line;
            new_line = false;
            if (t.kind == TokenKind::Mark && t.text == "(") ++depth;
            if (t.kind == TokenKind::Mark && t.text == ")") --depth;
            out.push_back(std::move(t));
        }
        Token end;
        end.at = at();
        end.on_new_line = true;
        out.push_back(end);
        return out;
    }

private:
    std::string_view s_;
    std::string_view file_;
    std::size_t i_ = 0;
    std::uint32_t line_ = 1;
    std::size_t line_start_ = 0;

    Position at() const { return {line_, static_cast<std::uint32_t>(i_ - line_start_ + 1)}; }
    [[noreturn]] void fail(const std::string& message) const { syntax_error(file_, at(), message); }
    char peek(std::size_t n = 0) const { return i_ + n < s_.size() ? s_[i_ + n] : '\0'; }
    bool here(std::string_view text) const { return s_.substr(i_).starts_with(text); }
    void step() {
        if (s_[i_] == '\n') {
            ++line_;
            line_start_ = i_ + 1;
        }
        ++i_;
    }

    // spaces and comments; whether a line ended among them
    bool skip() {
        const std::uint32_t from = line_;
        while (i_ < s_.size()) {
            if (space(s_[i_])) step();
            else if (here("//")) {
                while (i_ < s_.size() && s_[i_] != '\n') step();
            } else if (here("/*")) {   // (they nest)
                int depth = 0;
                do {
                    if (i_ >= s_.size()) fail("a comment is not closed");
                    if (here("/*")) {
                        ++depth;
                        step();
                    } else if (here("*/")) {
                        --depth;
                        step();
                    }
                    step();
                } while (depth > 0);
            } else break;
        }
        return line_ != from;
    }

    // whether the text before (after) an operator belongs to it: no space, opening bracket or separator there
    bool left_touches(std::size_t at) const {
        if (at == 0) return false;
        const char c = s_[at - 1];
        return !space(c) && std::string_view("([{,;:").find(c) == std::string_view::npos && !s_.substr(0, at).ends_with("*/");
    }
    bool right_touches(std::size_t at, bool left) const {
        if (at >= s_.size()) return false;
        const char c = s_[at];
        if (c == '.') return !left;
        return !space(c) && std::string_view(")]},;:").find(c) == std::string_view::npos && !s_.substr(at).starts_with("/*") && !s_.substr(at).starts_with("//");
    }

    Token next() {
        Token t;
        t.at = at();
        const char c = peek();
        if (letter(c) || (c == '$' && (digit(peek(1)) || letter(peek(1))))) {
            t.kind = TokenKind::Word;
            do {
                t.text += peek();
                step();
            } while (letter(peek()) || digit(peek()));
            return t;
        }
        if (c == '`') {
            t.kind = TokenKind::Word;
            t.quoted = true;
            step();
            while (peek() != '`') {
                if (space(peek())) fail("a name in backquotes is not closed");
                t.text += peek();
                step();
            }
            step();
            return t;
        }
        if (digit(c)) return number(std::move(t));
        if (c == '"' || (c == '#' && (peek(1) == '"' || peek(1) == '#'))) return string(std::move(t));
        if (operator_char(c) || (c == '.' && peek(1) == '.')) return oper(std::move(t));
        if (std::string_view("()[]{},;:.@#\\").find(c) != std::string_view::npos) {
            t.kind = TokenKind::Mark;
            t.text = c;
            t.touches_left = left_touches(i_);
            step();
            t.touches_right = right_touches(i_, false);
            return t;
        }
        fail(std::string("a character Swift does not use here: '") + c + "'");
    }

    Token oper(Token t) {
        const std::size_t from = i_;
        const bool left = left_touches(from);
        t.kind = TokenKind::Operator;
        if (left && (peek() == '!' || peek() == '?')) {
            step();   // `x!`, `x?`: an operator of its own whatever follows
        } else {
            const bool dots = peek() == '.';
            while (operator_char(peek()) || (dots && peek() == '.')) {
                if (i_ != from && (here("//") || here("/*"))) break;
                step();
            }
        }
        t.text = std::string(s_.substr(from, i_ - from));
        t.touches_left = left;
        t.touches_right = right_touches(i_, left);
        if (t.text == "=" || t.text == "->") t.kind = TokenKind::Mark;
        return t;
    }

    Token number(Token t) {
        const auto digits = [&](auto&& accepted) {
            std::string out;
            while (accepted(peek()) || peek() == '_') {
                if (peek() != '_') out += peek();
                step();
            }
            return out;
        };
        const auto hex = [](char c) { return digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); };
        int base = 10;
        if (here("0x")) base = 16;
        else if (here("0o")) base = 8;
        else if (here("0b")) base = 2;
        if (base != 10) {
            step();
            step();
        }
        std::string text = base == 16 ? digits(hex) : digits(digit);
        bool fraction = false;
        if (base == 10 || base == 16) {
            if (peek() == '.' && (base == 16 ? hex(peek(1)) : digit(peek(1)))) {
                // (`0x1.max` is a member; a hexadecimal fraction always has its exponent)
                std::size_t k = i_ + 1;
                while (k < s_.size() && (hex(s_[k]) || s_[k] == '_')) ++k;
                if (base == 10 || (k < s_.size() && (s_[k] == 'p' || s_[k] == 'P'))) {
                    fraction = true;
                    step();
                    text += "." + (base == 16 ? digits(hex) : digits(digit));
                }
            }
            const char e = base == 16 ? 'p' : 'e';
            if ((peek() | 0x20) == e && (digit(peek(1)) || ((peek(1) == '-' || peek(1) == '+') && digit(peek(2))))) {
                fraction = true;
                text += e;
                step();
                if (peek() == '-' || peek() == '+') {
                    if (peek() == '-') text += '-';
                    step();
                }
                text += digits(digit);
            }
        }
        if (letter(peek())) fail("a number with a letter after it");
        t.text = text;
        const char* const end = text.data() + text.size();
        if (fraction) {
            t.kind = TokenKind::Float;
            const auto r = std::from_chars(text.data(), end, t.floating, base == 16 ? std::chars_format::hex : std::chars_format::general);
            if (r.ec != std::errc() || r.ptr != end) fail("a number out of range: " + text);
            return t;
        }
        t.kind = TokenKind::Integer;
        const auto r = std::from_chars(text.data(), end, t.integer, base);
        if (r.ec != std::errc() || r.ptr != end) fail("an integer out of range: " + text);
        return t;
    }

    // "text", """lines""" and both between # marks, where the backslash of an escape is followed by as many
    Token string(Token t) {
        t.kind = TokenKind::String;
        std::string marks;
        while (peek() == '#') {
            marks += '#';
            step();
        }
        if (peek() != '"') fail("a # that opens no string");
        const bool lines = here("\"\"\"");
        const std::string close = (lines ? "\"\"\"" : "\"") + marks, escape = "\\" + marks;
        for (int k = 0; k < (lines ? 3 : 1); ++k) step();
        std::string indent;
        if (lines) {
            while (peek() == ' ' || peek() == '\t' || peek() == '\r') step();
            if (peek() != '\n') fail("the text of a \"\"\" string starts on the next line");
            step();
            // the spaces before the closing marks are taken from every line
            std::size_t k = i_;
            for (;; ++k) {
                k = s_.find(close, k);
                if (k == std::string_view::npos) fail("a string is not closed");
                const std::size_t begin = s_.rfind('\n', k) + 1;
                if (std::ranges::all_of(s_.substr(begin, k - begin), [](char c) { return c == ' ' || c == '\t'; })) {
                    indent = s_.substr(begin, k - begin);
                    break;
                }
            }
            take_indent(indent, close);
        }
        std::string text;
        for (;;) {
            if (i_ >= s_.size() || (!lines && peek() == '\n')) fail("a string is not closed");
            if (here(close)) break;
            if (here(escape)) {
                for (std::size_t k = 0; k < escape.size(); ++k) step();
                if (peek() == '(') {
                    step();
                    if (!text.empty()) t.parts.emplace_back(std::move(text));
                    text.clear();
                    t.parts.emplace_back(Interpolation{run(true)});
                    step();
                    continue;
                }
                escaped(text, lines, indent, close);
                continue;
            }
            const char c = peek();
            step();
            if (c == '\r' && peek() == '\n') continue;
            text += c;
            if (lines && c == '\n') take_indent(indent, close);
        }
        for (std::size_t k = 0; k < close.size(); ++k) step();
        if (lines && text.ends_with('\n')) text.pop_back();   // (the line end before the closing marks is not of the text)
        if (!text.empty()) t.parts.emplace_back(std::move(text));
        return t;
    }
    void take_indent(const std::string& indent, const std::string& close) {
        if (here(indent)) {
            for (std::size_t k = 0; k < indent.size(); ++k) step();
        } else if (peek() != '\n' && peek() != '\r' && !here(close)) fail("a line of a \"\"\" string starts before its closing marks do");
    }
    void escaped(std::string& text, bool lines, const std::string& indent, const std::string& close) {
        const char c = peek();
        step();
        switch (c) {
            case 'n': text += '\n'; return;
            case 'r': text += '\r'; return;
            case 't': text += '\t'; return;
            case '0': text += '\0'; return;
            case '"': case '\'': case '\\': text += c; return;
            case 'u': {
                if (peek() != '{') fail("\\u needs its number in braces");
                step();
                std::string digits;
                while (peek() != '}') {
                    if (i_ >= s_.size() || digits.size() > 8) fail("\\u{ is not closed");
                    digits += peek();
                    step();
                }
                step();
                std::uint32_t code = 0;
                const auto r = std::from_chars(digits.data(), digits.data() + digits.size(), code, 16);
                if (r.ec != std::errc() || r.ptr != digits.data() + digits.size() || code > 0x10FFFF || (code >= 0xD800 && code < 0xE000)) fail("not a character's number: " + digits);
                append_utf8(text, code);
                return;
            }
            default:
                if (lines && (c == '\n' || c == ' ' || c == '\t' || c == '\r')) {   // (a line that goes on in the next)
                    char d = c;
                    while (d != '\n') {
                        if (!space(d) || i_ >= s_.size()) fail("an escape Swift does not have");
                        d = peek();
                        step();
                    }
                    take_indent(indent, close);
                    return;
                }
                fail(std::string("an escape Swift does not have: \\") + c);
        }
    }
};

}  // namespace

std::vector<Token> tokens(std::string_view source, std::string_view file) {
    if (source.starts_with("\xEF\xBB\xBF")) source.remove_prefix(3);
    return Lexer(source, file).run(false);
}

}  // namespace cb::translate::frontends::swift
