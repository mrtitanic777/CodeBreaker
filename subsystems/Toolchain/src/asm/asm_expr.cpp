#include "toolchain/asm/asm_expr.hpp"

#include <cctype>
#include <format>
#include <limits>
#include <optional>
#include <span>
#include <vector>

#include "core/intmath.hpp"
#include "core/text.hpp"

namespace cb::decompile::asm_expr {

namespace expr_detail {

// ---- what the Syntaxes share ----------------------------------------------------------------------------------------------------

// The error of a Syntax's wording: Z80 `why in "expr"`, Gnu `expr (why)`, A64 `bad expression 'expr': why`.
[[noreturn]] void fail(const Syntax& syntax, std::string_view expr, const std::string& why) {
    switch (syntax.errors) {
        case Syntax::Errors::A64: throw ParseError("", 0, 0, "bad expression '" + std::string(expr) + "': " + why);
        case Syntax::Errors::Gnu: throw ParseError("", 0, 0, std::string(expr) + " (" + why + ")");
        default: throw ParseError("", 0, 0, std::format("{} in \"{}\"", why, expr));
    }
}

bool is_digit(char c) { return c >= '0' && c <= '9'; }
bool is_hex_digit(char c) { return is_digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
bool in_set(std::string_view set, char c) { return set.find(c) != std::string_view::npos; }

// A name starts with a letter, '_' or one of the Syntax's extra characters; digits (and, for UTF-8 names, the bytes of a multi-byte
// character) may follow.
bool name_start(const Syntax& s, char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_' || in_set(s.name_extra, c); }
bool name_char(const Syntax& s, char c) { return name_start(s, c) || is_digit(c) || (s.utf8_names && static_cast<unsigned char>(c) >= 0x80); }

// A name's value: not found is an UnknownLabel (or, in the Syntaxes whose assembler had a lenient first pass, 0 when `lenient`, else a
// ParseError of their own wording).
std::int64_t resolve(const Syntax& s, std::string_view expr, const NameLabels& labels, std::string_view name, bool lenient) {
    if (const auto it = labels.find(name); it != labels.end()) return it->second;
    switch (s.errors) {
        case Syntax::Errors::A64:
            if (lenient) return 0;
            fail(s, expr, "undefined symbol '" + std::string(name) + "'");
        case Syntax::Errors::Flat:
            if (lenient) return 0;
            throw ParseError("", 0, 0, "unknown name '" + std::string(name) + "'");
        default: throw UnknownLabel(std::string(name));
    }
}

std::int64_t wrap_add(std::int64_t a, std::int64_t b) { return static_cast<std::int64_t>(static_cast<std::uint64_t>(a) + static_cast<std::uint64_t>(b)); }
std::int64_t wrap_sub(std::int64_t a, std::int64_t b) { return static_cast<std::int64_t>(static_cast<std::uint64_t>(a) - static_cast<std::uint64_t>(b)); }
std::int64_t wrap_mul(std::int64_t a, std::int64_t b) { return static_cast<std::int64_t>(static_cast<std::uint64_t>(a) * static_cast<std::uint64_t>(b)); }
std::int64_t wrap_neg(std::int64_t a) { return wrap_sub(0, a); }

// ---- Tokenized: split first, then parse (z80, m68k) ---------------------------------------------------------------------------

struct Token {
    bool is_number = false;
    std::int64_t number = 0;
    std::string_view op;      // for an operator: "-" "+" "*" "/" "(" ")" "&" "|" "^" "~" "<" ">" "<<" ">>"
};

[[noreturn]] void too_large(std::string_view expr) { throw ParseError("", 0, 0, "number too large in \"" + std::string(expr) + "\""); }

// Tokens of an expression; a label is resolved as it is read (so an unknown one is reported before a syntax error).
std::vector<Token> tokenize(const Syntax& s, std::string_view expr, const NameLabels& labels, std::uint32_t pc) {
    std::vector<Token> out;
    auto number = [&](std::string_view digits, int base) -> bool {
        auto v = text::parse_int<std::int64_t>(digits, base);
        if (!v) return false;
        out.push_back({true, *v, {}});
        return true;
    };
    for (std::size_t i = 0; i < expr.size();) {
        const char c = expr[i];
        if (text::is_space(c)) {
            ++i;
            continue;
        }
        const std::string_view rest = expr.substr(i);
        std::size_t len = 0;
        if (c == '$' && s.dollar_hex) {
            while (1 + len < rest.size() && is_hex_digit(rest[1 + len])) ++len;
            if (len == 0) {   // `$` alone: here
                if (s.here != '$') throw ParseError("", 0, 0, std::format("unexpected '{}' in \"{}\"", c, expr));
                out.push_back({true, static_cast<std::int64_t>(pc), {}});
                ++i;
                continue;
            }
            if (!number(rest.substr(1, len), 16)) too_large(expr);
            i += 1 + len;
            continue;
        }
        if (s.hex_0x && c == '0' && rest.size() > 2 && rest[1] == 'x' && is_hex_digit(rest[2])) {
            len = 2;
            while (len < rest.size() && is_hex_digit(rest[len])) ++len;
            if (!number(rest.substr(2, len - 2), 16)) too_large(expr);
            i += len;
            continue;
        }
        if (is_digit(c)) {
            // 1Fh: a digit, hex digits, h, and no word character after
            if (s.hex_h_suffix) {
                std::size_t h = 1;
                while (h < rest.size() && is_hex_digit(rest[h])) ++h;
                if (h < rest.size() && (rest[h] == 'h' || rest[h] == 'H') && (h + 1 == rest.size() || !name_char(s, rest[h + 1]))) {
                    if (!number(rest.substr(0, h), 16)) too_large(expr);
                    i += h + 1;
                    continue;
                }
            }
            len = 1;
            while (len < rest.size() && is_digit(rest[len])) ++len;
            if (!number(rest.substr(0, len), 10)) too_large(expr);
            i += len;
            continue;
        }
        if (s.percent_binary && c == '%' && rest.size() > 1 && (rest[1] == '0' || rest[1] == '1')) {
            len = 1;
            while (len < rest.size() && (rest[len] == '0' || rest[len] == '1')) ++len;
            if (!number(rest.substr(1, len - 1), 2)) too_large(expr);
            i += len;
            continue;
        }
        if (s.char_literals && c == '\'' && rest.size() >= 3) {   // 'c': the character's code (a UTF-8 character is read whole)
            const auto lead = static_cast<unsigned char>(rest[1]);
            const std::size_t n = lead < 0x80 ? 1 : lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 0;
            if (n != 0 && rest.size() > 1 + n && rest[1 + n] == '\'') {
                std::int64_t code = n == 1 ? lead : lead & (0xFF >> (n + 1));
                for (std::size_t k = 2; k < 1 + n; ++k) code = (code << 6) | (static_cast<unsigned char>(rest[k]) & 0x3F);
                out.push_back({true, code, {}});
                i += 2 + n;
                continue;
            }
        }
        if (name_start(s, c)) {
            len = 1;
            while (len < rest.size() && name_char(s, rest[len])) ++len;
            auto it = labels.find(rest.substr(0, len));
            if (it == labels.end()) throw UnknownLabel(std::string(rest.substr(0, len)));
            out.push_back({true, it->second, {}});
            i += len;
            continue;
        }
        if (rest.starts_with("<<") || rest.starts_with(">>")) {
            out.push_back({false, 0, rest.substr(0, 2)});
            i += 2;
            continue;
        }
        if (std::string_view("-+*/()&|^~<>").find(c) != std::string_view::npos) {
            out.push_back({false, 0, rest.substr(0, 1)});
            ++i;
            continue;
        }
        throw ParseError("", 0, 0, std::format("unexpected '{}' in \"{}\"", c, expr));
    }
    return out;
}

// A recursive-descent evaluator over the tokens, with the integer operators and their precedence:
// | then ^ then & then << >> then + - then * / (floor division) then unary + - ~. Every step is checked for overflow.
class TokenParser {
public:
    TokenParser(const Syntax& syntax, std::span<const Token> tokens, std::string_view expr) : syntax_(syntax), tokens_(tokens), expr_(expr) {}

    std::int64_t parse() {
        if (tokens_.empty()) bad("empty expression");
        std::int64_t v = bit_or();
        if (at_ != tokens_.size()) bad("unexpected token");
        return v;
    }

private:
    [[noreturn]] void bad(const char* why) const { fail(syntax_, expr_, why); }
    bool accept(std::string_view op) {
        if (at_ < tokens_.size() && !tokens_[at_].is_number && tokens_[at_].op == op) {
            ++at_;
            return true;
        }
        return false;
    }
    std::int64_t checked(std::optional<std::int64_t> v) const {
        if (!v) bad("arithmetic overflow");
        return *v;
    }

    std::int64_t bit_or() {
        std::int64_t v = bit_xor();
        while (accept("|")) v |= bit_xor();
        return v;
    }
    std::int64_t bit_xor() {
        std::int64_t v = bit_and();
        while (accept("^")) v ^= bit_and();
        return v;
    }
    std::int64_t bit_and() {
        std::int64_t v = shift();
        while (accept("&")) v &= shift();
        return v;
    }
    std::int64_t shift() {
        std::int64_t v = additive();
        for (;;) {
            const bool left = accept("<<");
            if (!left && !accept(">>")) return v;
            const std::int64_t n = additive();
            if (n < 0) bad("negative shift count");
            if (left) {
                if (v != 0 && (n >= 63 || ((v << n) >> n) != v)) bad("arithmetic overflow");
                v = n >= 64 ? 0 : v << n;
            } else {
                v = n >= 64 ? (v < 0 ? -1 : 0) : v >> n;
            }
        }
    }
    std::int64_t additive() {
        std::int64_t v = multiplicative();
        for (;;) {
            if (accept("+")) v = checked(checked_add(v, multiplicative()));
            else if (accept("-")) {
                const std::int64_t r = multiplicative();
                if (r == std::numeric_limits<std::int64_t>::min()) bad("arithmetic overflow");
                v = checked(checked_add(v, -r));
            } else return v;
        }
    }
    std::int64_t multiplicative() {
        std::int64_t v = unary();
        for (;;) {
            if (accept("*")) v = checked(checked_mul(v, unary()));
            else if (accept("/")) {
                const std::int64_t d = unary();
                if (d == 0) bad("division by zero");
                if (v == std::numeric_limits<std::int64_t>::min() && d == -1) bad("arithmetic overflow");
                v = floor_div(v, d);
            } else return v;
        }
    }
    std::int64_t unary() {
        if (accept("-")) {
            const std::int64_t v = unary();
            if (v == std::numeric_limits<std::int64_t>::min()) bad("arithmetic overflow");
            return -v;
        }
        if (accept("+")) return unary();
        if (accept("~")) return ~unary();
        return primary();
    }
    std::int64_t primary() {
        if (at_ >= tokens_.size()) bad("incomplete expression");
        const Token& t = tokens_[at_];
        if (t.is_number) {
            ++at_;
            return t.number;
        }
        if (accept("(")) {
            const std::int64_t v = bit_or();
            if (!accept(")")) bad("missing )");
            return v;
        }
        bad("unexpected operator");
    }

    const Syntax& syntax_;
    std::span<const Token> tokens_;
    std::string_view expr_;
    std::size_t at_ = 0;
};

std::int64_t eval_tokenized(const Syntax& s, std::string_view expr, const NameLabels& labels, std::uint32_t pc) {
    expr = text::trim(expr);
    if (s.star_alone_here && expr == "*") expr = "$";
    const std::vector<Token> tokens = tokenize(s, expr, labels, pc);
    std::span<const Token> all(tokens);
    // `<x` / `>x`: the low / high byte of what follows (WLA-DX)
    if (s.byte_prefix && !tokens.empty() && !tokens[0].is_number && (tokens[0].op == "<" || tokens[0].op == ">")) {
        const bool low = tokens[0].op == "<";
        const std::int64_t v = TokenParser(s, all.subspan(1), expr).parse();
        return low ? (v & 0xFF) : ((v >> 8) & 0xFF);
    }
    return TokenParser(s, all, expr).parse();
}

// ---- Scanned: parse by precedence straight from the characters (arm, mips, ppc, a64) --------------------------------------

class Scanner {
public:
    Scanner(const Syntax& syntax, std::string_view text, const NameLabels& labels, std::uint32_t pc, bool lenient)
        : syntax_(syntax), s_(text), labels_(labels), pc_(pc), lenient_(lenient) {}

    std::int64_t run() {
        const std::int64_t v = bit_or();
        skip();
        if (i_ != s_.size()) fail_here("unexpected '" + std::string(s_.substr(i_)) + "'");
        return v;
    }

private:
    [[noreturn]] void fail_here(const std::string& why) const { fail(syntax_, s_, why); }
    bool blank(char c) const { return syntax_.errors == Syntax::Errors::A64 ? (c == ' ' || c == '\t') : text::is_space(c); }
    void skip() {
        while (i_ < s_.size() && blank(s_[i_])) ++i_;
    }
    bool eat(std::string_view token) {
        skip();
        if (s_.substr(i_, token.size()) == token) {
            i_ += token.size();
            return true;
        }
        return false;
    }
    bool eat_op(char c) { return eat(std::string_view(&c, 1)); }

    std::int64_t bit_or() {
        std::int64_t v = syntax_.has_xor ? bit_xor() : bit_and();
        while (eat_op('|')) v |= syntax_.has_xor ? bit_xor() : bit_and();
        return v;
    }
    std::int64_t bit_xor() {
        std::int64_t v = bit_and();
        while (eat_op('^')) v ^= bit_and();
        return v;
    }
    std::int64_t bit_and() {
        std::int64_t v = shift();
        while (eat_op('&')) v &= shift();
        return v;
    }
    std::int64_t shift() {
        std::int64_t v = sum();
        for (;;) {
            const bool left = eat("<<");
            if (!left && !eat(">>")) return v;
            const std::int64_t n = sum();
            if (syntax_.arithmetic == Syntax::Arithmetic::Masked) {
                v = left ? static_cast<std::int64_t>(static_cast<std::uint64_t>(v) << (n & 63)) : v >> (n & 63);
            } else {
                if (n < 0 || n > 62) fail_here("shift out of range");
                v = left ? v << n : v >> n;
            }
        }
    }
    std::int64_t sum() {
        std::int64_t v = product();
        for (;;) {
            if (eat_op('+')) v = wrap_add(v, product());
            else if (eat_op('-')) v = wrap_sub(v, product());
            else return v;
        }
    }
    std::int64_t product() {
        std::int64_t v = unary();
        for (;;) {
            if (eat_op('*')) {
                v = wrap_mul(v, unary());
            } else if (syntax_.has_divide && eat_op('/')) {
                const std::int64_t d = unary();
                if (d == 0) fail_here("division by zero");
                v /= d;
            } else {
                return v;
            }
        }
    }
    std::int64_t unary() {
        skip();
        if (eat("-")) return wrap_neg(unary());
        if (eat("+")) return unary();
        if (eat("~")) return ~unary();
        if (syntax_.lo12 && eat(":lo12:")) return unary() & 0xFFF;
        const std::int64_t v = primary();
        return syntax_.at_parts ? relocated(v) : v;
    }
    // `x@ha`, `x@l`, `x@h`: the parts of a 32-bit address a lis / addi pair carries
    std::int64_t relocated(std::int64_t v) {
        if (eat("@ha")) return ((v + 0x8000) >> 16) & 0xFFFF;
        if (eat("@l")) return v & 0xFFFF;
        if (eat("@h")) return (v >> 16) & 0xFFFF;
        return v;
    }
    std::int64_t close(std::int64_t v) {
        if (!eat(")")) fail_here(syntax_.errors == Syntax::Errors::A64 ? "missing ')'" : "a ')' is missing");
        return v;
    }
    bool here_blocker(char c) const { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || in_set(syntax_.here_blocker_extra, c); }
    std::int64_t primary() {
        skip();
        if (i_ >= s_.size()) fail_here("an operand is missing");
        if (syntax_.hi_lo_functions) {
            if (eat("%hi(")) return ((close(bit_or()) + 0x8000) >> 16) & 0xFFFF;
            if (eat("%lo(")) return close(bit_or()) & 0xFFFF;
        }
        if (eat("(")) return close(bit_or());
        const char c = s_[i_];
        if (is_digit(c)) return syntax_.digits_wrap ? number_wrapping() : number_checked();
        if (syntax_.here != 0 && c == syntax_.here && (i_ + 1 >= s_.size() || !here_blocker(s_[i_ + 1]))) {
            ++i_;
            return pc_;   // here
        }
        if (name_start(syntax_, c)) {
            const std::size_t from = i_;
            while (i_ < s_.size() && name_char(syntax_, s_[i_])) ++i_;
            return resolve(syntax_, s_, labels_, s_.substr(from, i_ - from), lenient_);
        }
        fail_here(std::string("unexpected '") + c + "'");
    }
    // The digits that follow a 0x / 0b prefix, taken whole and read in one go (a number that does not fit 64 bits is refused).
    std::int64_t number_checked() {
        const std::size_t from = i_;
        int base = 10;
        if (syntax_.hex_0x && (s_.substr(i_, 2) == "0x" || s_.substr(i_, 2) == "0X")) {
            base = 16;
            i_ += 2;
        } else if (syntax_.binary_0b && (s_.substr(i_, 2) == "0b" || s_.substr(i_, 2) == "0B")) {
            base = 2;
            i_ += 2;
        }
        const std::size_t digits = i_;
        while (i_ < s_.size() && std::isxdigit(static_cast<unsigned char>(s_[i_])) && (base == 16 || is_digit(s_[i_]))) ++i_;
        const auto v = text::parse_int<std::uint64_t>(s_.substr(digits, i_ - digits), base);
        if (!v || i_ == digits) fail_here("'" + std::string(s_.substr(from, i_ - from)) + "' is not a number");
        return static_cast<std::int64_t>(*v);
    }
    // Digit by digit: one that is not of the base ends the number, and a number too big wraps.
    std::int64_t number_wrapping() {
        std::size_t j = i_;
        unsigned base = 10;
        if (syntax_.hex_0x && s_[j] == '0' && j + 1 < s_.size() && (s_[j + 1] == 'x' || s_[j + 1] == 'X')) {
            base = 16;
            j += 2;
        } else if (syntax_.binary_0b && s_[j] == '0' && j + 1 < s_.size() && (s_[j + 1] == 'b' || s_[j + 1] == 'B')) {
            base = 2;
            j += 2;
        }
        std::uint64_t v = 0;
        const std::size_t start = j;
        while (j < s_.size() && std::isxdigit(static_cast<unsigned char>(s_[j]))) {
            const char d = s_[j];
            const unsigned digit = is_digit(d) ? static_cast<unsigned>(d - '0') : static_cast<unsigned>(std::tolower(d) - 'a' + 10);
            if (digit >= base) break;
            v = v * base + digit;
            ++j;
        }
        if (j == start) fail_here("a number is missing its digits");
        i_ = j;
        return static_cast<std::int64_t>(v);
    }

    const Syntax& syntax_;
    std::string_view s_;
    const NameLabels& labels_;
    std::uint32_t pc_;
    bool lenient_;
    std::size_t i_ = 0;
};

// ---- Flat: terms joined by + and -, no precedence (cp1610, Odyssey 2, Channel F) --------------------------------------------

std::int64_t eval_flat(const Syntax& s, std::string_view expr, const NameLabels& labels, bool lenient) {
    const std::string_view e = text::trim(expr);
    if (e.empty()) throw ParseError("", 0, 0, "an operand is missing");
    const auto unreadable = [&]() -> ParseError { return ParseError("", 0, 0, "cannot read '" + std::string(e) + "' as a value"); };
    std::int64_t total = 0;
    std::size_t i = 0;
    int sign = 1;
    bool expect_term = true;
    while (i < e.size()) {
        if (e[i] == ' ' || e[i] == '\t') {
            ++i;
            continue;
        }
        if (e[i] == '+' || e[i] == '-') {
            if (e[i] == '-') sign = -sign;
            ++i;
            expect_term = true;
            continue;
        }
        if (!expect_term) throw unreadable();
        bool low = false, high = false;
        if (s.byte_prefix) {
            if (e[i] == '<') { low = true; ++i; }
            else if (e[i] == '>') { high = true; ++i; }
        }
        std::size_t j = i;
        while (j < e.size() && (std::isalnum(static_cast<unsigned char>(e[j])) || e[j] == '_' || in_set(s.name_extra, e[j]))) ++j;
        const std::string_view term = e.substr(i, j - i);
        if (term.empty()) throw unreadable();
        std::int64_t v = 0;
        const auto number = [&](std::string_view digits, int base) {
            const auto p = text::parse_int<std::int64_t>(digits, base);
            if (!p) throw ParseError("", 0, 0, "cannot read '" + std::string(term) + "' as a number");
            return *p;
        };
        if (s.dollar_hex && term[0] == '$' && (term.size() > 1 || !s.bare_dollar_is_name)) v = number(term.substr(1), 16);
        else if (s.percent_binary && term[0] == '%' && term.size() > 1) v = number(term.substr(1), 2);
        else if (s.hex_0x && term.size() > 2 && term[0] == '0' && (term[1] == 'x' || term[1] == 'X')) v = number(term.substr(2), 16);
        else if (is_digit(term[0])) v = number(term, 10);
        else v = resolve(s, expr, labels, term, lenient);
        if (low) v &= 0xFF;
        if (high) v = (v >> 8) & 0xFF;
        total = wrap_add(total, sign * v);
        sign = 1;
        expect_term = false;
        i = j;
    }
    return total;
}

}  // namespace expr_detail

std::int64_t eval(std::string_view expr, const NameLabels& labels, const Syntax& syntax, std::uint32_t pc, bool lenient) {
    switch (syntax.grammar) {
        case Syntax::Grammar::Tokenized: return expr_detail::eval_tokenized(syntax, expr, labels, pc);
        case Syntax::Grammar::Scanned: return expr_detail::Scanner(syntax, expr, labels, pc, lenient).run();
        case Syntax::Grammar::Flat: return expr_detail::eval_flat(syntax, expr, labels, lenient);
    }
    throw ParseError("", 0, 0, "unknown expression grammar");
}

Result<std::int64_t> try_eval(std::string_view expr, const NameLabels& labels, const Syntax& syntax, std::uint32_t pc, bool lenient) {
    try {
        return eval(expr, labels, syntax, pc, lenient);
    } catch (const UnknownLabel& e) {   // (each caught by its own type so that Result keeps the dynamic type)
        return e;
    } catch (const ParseError& e) {
        return e;
    }
}

std::vector<std::string> split_operands(std::string_view s) {
    std::vector<std::string> out;
    int depth = 0;
    std::string cur;
    for (char c : s) {
        if (c == '(') ++depth;
        else if (c == ')') --depth;
        if (c == ',' && depth == 0) {
            out.emplace_back(text::trim(cur));
            cur.clear();
        } else {
            cur += c;
        }
    }
    if (!text::trim(cur).empty()) out.emplace_back(text::trim(cur));
    return out;
}

bool balanced(std::string_view s) {
    int depth = 0;
    for (char c : s) {
        depth += c == '(';
        depth -= c == ')';
        if (depth < 0) return false;
    }
    return depth == 0;
}

}  // namespace cb::decompile::asm_expr
