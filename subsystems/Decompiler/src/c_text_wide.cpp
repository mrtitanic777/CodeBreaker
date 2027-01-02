// decompile/c_text_wide.cpp -- values of 9 to 16 bytes in the decompiler's x64 C (see c_text_internal.hpp).
//
// The decompiler's C has values as wide as a vector register, and the operators C has for numbers on them: `axVar3 = axVar1 & axVar2;`,
// `axVar4._2_10_ = SUB1510(axVar5 << 0x28,5);`, `pshuflw(axVar6,axVar6,0)`. C has no such numbers. Each such value is made a structure of sixteen bytes,
// passed and given back by value, and each operator a function of the header (wide_header). An expression this does not know is left as it was: the
// compiler says so.
#include <algorithm>
#include <array>
#include <cctype>
#include <format>
#include <map>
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

constexpr int kWidest = 16;

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; }

// The bytes of a type by the number in its name (`uint2`, `xunknown4`, `unkbyte10`); 0: not one of these.
int bytes_of(std::string_view type) {
    if (type == "char" || type == "bool" || type == "byte") return 1;
    if (type == "float") return 4;
    if (type == "double") return 8;
    for (const std::string_view stem : {"xunknown", "unkbyte", "unkuint", "unkint", "uint", "int", "float"})
        if (type.starts_with(stem) && type.size() > stem.size() && type.size() <= stem.size() + 2)
            return text::parse_int<int>(type.substr(stem.size())).value_or(0);
    return 0;
}

// The instructions on sixteen bytes the header has a function for, each operand sixteen bytes; those whose last operand is a number.
const std::set<std::string, std::less<>> kVectorPairs = {
    "packssdw", "packsswb", "packuswb", "pmulhw",  "pmulhuw", "pmullw",  "psubusw", "psubusb", "paddusw", "paddusb", "psubsw",  "psubsb",    "paddsw", "paddsb", "pavgb",
    "pavgw",    "pmaxub",   "pminub",   "pmaxsw",  "pminsw",  "pmuludq", "pshufb",  "pmaddwd", "psadbw",  "pmaddubsw", "addps",  "subps",    "mulps",  "divps",
    "addpd",    "subpd",    "mulpd",    "divpd",   "minps",   "maxps",   "minpd",   "maxpd",  "aesenc",  "aesenclast", "aesdec", "aesdeclast"};
const std::set<std::string, std::less<>> kVectorShifts = {"psraw", "psrad", "psrlw", "psrld", "psrlq", "psllw", "pslld", "psllq"};
const std::set<std::string, std::less<>> kVectorShuffles = {"pshuflw", "pshufhw", "pshufd", "aeskeygenassist"};   // (the register's old value first, which is all written)

// An expression's C, and what it is: a structure of `size` bytes' worth of value (wide), or a number as C has them.
struct Value {
    std::string c;
    int size = 0;   // 0: a number whose width the text does not say
    bool wide = false;
    std::string place = {};   // a structure's field: where it is, which is what arithmetic on it is done with
};

// A structure's field of 9 to 16 bytes is marked so while this works: `p->f_10__w16`.
std::optional<std::pair<std::string, int>> wide_field(std::string_view w) {
    const std::size_t mark = w.rfind("__w");
    if (!w.starts_with("f_") || mark == std::string_view::npos) return std::nullopt;
    const auto size = text::parse_int<int>(w.substr(mark + 3));
    if (!size) return std::nullopt;
    return std::pair{std::string(w.substr(0, mark)), *size};
}

struct Names {
    std::map<std::string, int, std::less<>> arrays;     // a variable of 9 to 16 bytes -> its bytes
    std::set<std::string, std::less<>> pointers;        // a pointer to sixteen bytes
    std::set<std::string, std::less<>> pairs;           // a result in two registers (`two_words tVar3;`)
    std::set<std::string, std::less<>> negative;        // those of `arrays` that hold a number with a sign
    bool always = false;                                // every product and quotient is this pass's
    bool products = false;                              // whether a product of two wide values is this pass's: where no half of one is taken, which another pass writes
};

// Thrown where the text is none of what this knows; the statement is left alone.
struct Unknown {};

std::optional<std::string> statement(const std::string& s, const Names& names);

class Expression {
public:
    Expression(std::string_view text, const Names& names) : s_(text), names_(names) {}

    Value whole() {
        Value v = binary(0);
        space();
        if (at_ != s_.size()) throw Unknown{};
        return v;
    }

    // Whether any part of `text` is a value only this pass knows.
    static bool marked(std::string_view text, const Names& names) {
        for (std::size_t k = 0; k < text.size();) {
            if (!word_char(text[k])) {
                ++k;
                continue;
            }
            std::size_t end = k;
            while (end < text.size() && word_char(text[end])) ++end;
            const std::string_view w = text.substr(k, end - k);
            if (names.arrays.contains(w) || names.pointers.contains(w) || kVectorPairs.contains(w) || kVectorShifts.contains(w) || kVectorShuffles.contains(w) || w == "aesimc") return true;
            if (bytes_of(w) > 8 || wide_field(w)) return true;
            if (w.size() > 3 && w[0] == '_' && w.back() == '_' && k > 0 && text[k - 1] == '.' && piece(w) && piece(w)->second > 8) return true;
            for (const std::string_view f : {"SUB", "ZEXT", "SEXT", "CONCAT"})
                if (w.starts_with(f) && w.size() >= f.size() + 2 && std::ranges::all_of(w.substr(f.size()), [](char c) { return c >= '0' && c <= '9'; })) {
                    const int a = w[f.size()] - '0', b = w[f.size() + 1] - '0';   // (two digits: one each)
                    if (w.size() > f.size() + 2 || a == 9 || b == 9 || (f == "CONCAT" && a + b > 8)) return true;
                }
            k = end;
        }
        return text.find("(*) [16]") != std::string_view::npos || text.find("(*)[16]") != std::string_view::npos || text.find(" [16])") != std::string_view::npos ||
               text.find("(two_words)") != std::string_view::npos;
    }

    // `_2_10_`: ten bytes from the third on.
    static std::optional<std::pair<int, int>> piece(std::string_view w) {
        if (w.size() < 5 || w.front() != '_' || w.back() != '_') return std::nullopt;
        const std::size_t mid = w.find('_', 1);
        if (mid == std::string_view::npos || mid + 1 >= w.size() - 1) return std::nullopt;
        const auto offset = text::parse_int<int>(w.substr(1, mid - 1)), size = text::parse_int<int>(w.substr(mid + 1, w.size() - mid - 2));
        if (!offset || !size) return std::nullopt;
        return std::pair{*offset, *size};
    }

    static std::string widened(const Value& v) {
        if (v.wide) return v.c;
        const auto a_function = [](std::string_view c) {   // (which may give back two registers)
            std::size_t k = 4;
            while (k < c.size() && word_char(c[k])) ++k;
            if (!c.starts_with("sub_") || k >= c.size() || c[k] != '(') return false;
            for (int depth = 0; k < c.size(); ++k) {
                if (c[k] == '\'' || c[k] == '"') k = past_quoted(c, k) - 1;
                else if (c[k] == '(') ++depth;
                else if (c[k] == ')' && --depth == 0) return k + 1 == c.size();
            }
            return false;
        };
        if (a_function(v.c)) return std::format("__cb_wpair({})", v.c);
        return std::format("__cb_wz({})", v.c);
    }

private:
    void space() {
        while (at_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[at_])) != 0) ++at_;
    }
    bool take(std::string_view t) {
        space();
        if (s_.substr(at_, t.size()) != t) return false;
        at_ += t.size();
        return true;
    }
    std::string_view word_here() const {
        std::size_t end = at_;
        while (end < s_.size() && word_char(s_[end])) ++end;
        return s_.substr(at_, end - at_);
    }
    // The place after the character or the string that `text` has at `at` (`'\0'`, `"a,(b"`).
    static std::size_t past_quoted(std::string_view text, std::size_t at) {
        const char quote = text[at];
        for (++at; at < text.size(); ++at) {
            if (text[at] == '\\') ++at;
            else if (text[at] == quote) return at + 1;
        }
        throw Unknown{};
    }
    // The text from the bracket here to its partner, which is passed.
    std::string_view bracketed() {
        const char open = s_[at_], close = open == '(' ? ')' : ']';
        int depth = 0;
        const std::size_t from = at_;
        for (; at_ < s_.size(); ++at_) {
            if (s_[at_] == '\'' || s_[at_] == '"') at_ = past_quoted(s_, at_) - 1;
            else if (s_[at_] == open) ++depth;
            else if (s_[at_] == close && --depth == 0) return ++at_, s_.substr(from + 1, at_ - from - 2);
        }
        throw Unknown{};
    }
    static std::vector<std::string_view> arguments(std::string_view list) {
        std::vector<std::string_view> out;
        int depth = 0;
        std::size_t from = 0;
        for (std::size_t k = 0; k < list.size(); ++k) {
            if (list[k] == '\'' || list[k] == '"') k = past_quoted(list, k) - 1;
            else if (list[k] == '(' || list[k] == '[') ++depth;
            else if (list[k] == ')' || list[k] == ']') --depth;
            else if (list[k] == ',' && depth == 0) out.push_back(list.substr(from, k - from)), from = k + 1;
        }
        if (!text::trim(list).empty()) out.push_back(list.substr(from));
        return out;
    }
    Value of(std::string_view part) const {
        if (!marked(part, names_)) return {std::string(text::trim(part)), 0, false};
        return Expression(part, names_).whole();
    }

    static int power(std::string_view op) {
        static const std::map<std::string_view, int> table = {{"||", 1}, {"&&", 2}, {"|", 3}, {"^", 4}, {"&", 5}, {"==", 6}, {"!=", 6}, {"<", 7}, {">", 7}, {"<=", 7},
                                                              {">=", 7}, {"<<", 8}, {">>", 8}, {"+", 9}, {"-", 9}, {"*", 10}, {"/", 10}, {"%", 10}};
        return table.at(op);
    }
    std::string_view operator_here() {
        space();
        for (const std::string_view op : {"||", "&&", "==", "!=", "<=", ">=", "<<", ">>", "|", "^", "&", "<", ">", "+", "-", "*", "/", "%"})
            if (s_.substr(at_, op.size()) == op) return op;
        return {};
    }

    Value binary(int least) {
        Value a = unary();
        for (;;) {
            const std::string_view op = operator_here();
            if (op.empty() || power(op) < least + (least == 0 ? 1 : 0) || power(op) <= least) return a;
            at_ += op.size();
            const Value b = binary(power(op));
            if (!a.wide && !b.wide) {
                a = {std::format("{} {} {}", a.c, op, b.c), 0, false};
                continue;
            }
            const int size = std::max(a.size, b.size);
            if ((op == "+" || op == "-") && !a.place.empty() && !b.wide) {   // (`p->f_10 + n`: its address)
                a = {std::format("{} {} {}", a.place, op, b.c), 8, false};
                continue;
            }
            const auto sign = [&](const Value& v) { return v.c.starts_with("__cb_wsx(") || std::ranges::any_of(names_.negative, [&](const std::string& n) { return v.c == std::format("__cb_wl({}, 16)", n); }); };
            if ((op == "<<" || op == ">>") && a.wide && !b.wide) a = {std::format("__cb_w{}({}, (int)({}), {})", op == "<<" ? "shl" : "shr", a.c, b.c, a.size), a.size, true};
            else if (op == "&" || op == "|" || op == "^") a = {std::format("__cb_w{}({}, {})", op == "&" ? "and" : op == "|" ? "or" : "xor", widened(a), widened(b)), size, true};
            else if (op == "*" && names_.products) a = {std::format("__cb_wmul({}, {})", widened(a), widened(b)), 16, true};
            else if (op == "+" && names_.products) a = {std::format("__cb_wadd({}, {})", widened(a), widened(b)), 16, true};
            else if ((op == "/" || op == "%") && names_.products) a = {std::format("__cb_wdiv({}, {}, {}, {})", widened(a), widened(b), sign(a) || sign(b) ? 1 : 0, op == "%" ? 1 : 0), 16, true};
            else if (op == "==" || op == "!=") a = {std::format("({}__cb_weq({}, {}))", op == "!=" ? "!" : "", widened(a), widened(b)), 1, false};
            else throw Unknown{};
        }
    }

    Value unary() {
        space();
        if (at_ >= s_.size()) throw Unknown{};
        const char c = s_[at_];
        if (c == '~') {
            ++at_;
            const Value v = unary();
            return v.wide ? Value{std::format("__cb_wnot({}, {})", v.c, v.size), v.size, true} : Value{"~" + v.c, v.size, false};
        }
        if (c == '-' || c == '!') {
            ++at_;
            const Value v = unary();
            if (v.wide) throw Unknown{};
            return {std::string(1, c) + v.c, 0, false};
        }
        if (c == '*') {
            ++at_;
            space();
            if (const std::string_view w = word_here(); names_.pointers.contains(w)) {   // (`*param_4`, sixteen bytes)
                at_ += w.size();
                return after({std::format("__cb_wl({}, 16)", w), 16, true}, std::string(w));
            }
            if (at_ < s_.size() && s_[at_] == '(') {   // `*(xunknown1 (*) [16])(expression)`
                const std::size_t back = at_;
                const std::string cast(bracketed());
                static const std::regex sixteen(R"(^\w+ *\(\*\) *\[16\]$)");
                if (std::regex_match(cast, sixteen)) {
                    const Value v = unary();
                    if (v.wide) throw Unknown{};
                    return after({std::format("__cb_wl((const void *)({}), 16)", v.c), 16, true}, std::format("((uint1 *)({}))", v.c));
                }
                at_ = back;
            }
            if (at_ < s_.size() && s_[at_] == '&') {   // (`*&param_1->f_30`, a member of sixteen bytes: the member)
                const std::size_t back = at_++;
                space();
                if (!word_here().empty())
                    if (const Value v = primary(); v.wide) return v;
                at_ = back;
            }
            const Value v = unary();
            if (!v.place.empty()) return {"*" + v.place, 0, false};
            if (v.wide) throw Unknown{};
            return {"*" + v.c, 0, false};
        }
        if (c == '&') {
            ++at_;
            const std::size_t from = at_;
            space();
            const std::string_view w = word_here();
            if (w.empty() || marked(w, names_)) throw Unknown{};
            const Value v = primary();
            if (!v.place.empty()) return {"&" + v.place, 8, false};
            if (v.wide) throw Unknown{};
            return {"&" + std::string(text::trim(s_.substr(from, at_ - from))), 0, false};
        }
        if (c == '(') {
            const std::string_view inside = bracketed();
            space();
            const std::string type(text::trim(inside));
            static const std::regex plain(R"(^(?:\w+)(?: ?\*+)?$)"), array(R"(^(\w+) *\[(\d+)\]$)");
            std::smatch m;
            const bool value_follows = at_ < s_.size() && (word_char(s_[at_]) || s_[at_] == '(' || s_[at_] == '*' || s_[at_] == '~' || s_[at_] == '-' || s_[at_] == '&');
            if (std::regex_match(type, m, array) && value_follows) {
                const Value v = unary();
                const int size = bytes_of(m[1].str()) * text::parse_int<int>(m[2].str()).value_or(0);
                if (size <= 8 || size > kWidest) throw Unknown{};
                return resized(v, size);
            }
            if (type == "two_words" && value_follows) return resized(unary(), 16);   // (its bytes: a wide value again)
            const bool known = bytes_of(type) != 0 || (type.ends_with("*") && std::regex_match(type, plain)) || type == "code" || type == "uint64_t" || type == "uint32_t";
            // (`(uint8)axStack_30`: where the array is -- the low bytes of what is in it are `axStack_30._0_8_`)
            if (const std::string_view w = word_here(); value_follows && known && (type.ends_with("*") || bytes_of(type) == 8) && names_.arrays.contains(w) && w.find("Ram") == std::string_view::npos) {
                const std::size_t past = at_ + w.size();
                if (past >= s_.size() || (s_[past] != '.' && s_[past] != '[')) {
                    at_ = past;
                    return {std::format("({}){}", type, w), 8, false};
                }
            }
            if (value_follows && std::regex_match(type, plain) && known && !names_.arrays.contains(type)) {
                const Value v = unary();
                const int size = type.ends_with("*") || type == "uint64_t" ? 8 : type == "uint32_t" ? 4 : bytes_of(type);
                if (!v.place.empty() && size == 8) return {std::format("({}){}", type, v.place), 8, false};
                if (size > 8) {
                    if (type.starts_with("unkint") || size > kWidest) throw Unknown{};
                    return resized(v, size);
                }
                if (v.wide) return {std::format("({}){}", odd(size) ? "uint8" : type, narrow(v, 0, size)), size, false};
                if (odd(size)) return {std::format("((uint8)({}) & {})", v.c, mask(size)), size, false};
                return {std::format("({}){}", type, v.c), size, false};
            }
            if (const std::vector<std::string_view> parts = arguments(inside); parts.size() > 1) {   // (`(x = 1, ax = ay, x < y)`)
                std::string list;
                for (const std::string_view each : parts) {
                    std::string one(text::trim(each));
                    if (marked(one, names_)) {
                        if (const std::optional<std::string> made = statement(one, names_)) {
                            one = *made;
                        } else {
                            const Value last = Expression(one, names_).whole();
                            if (last.wide) throw Unknown{};
                            one = last.c;
                        }
                    }
                    list += (list.empty() ? "" : ", ") + one;
                }
                return {"(" + list + ")", 0, false};
            }
            const Value v = of(inside);
            if (v.wide) return after(Value{v.c, v.size, true}, "");
            if (at_ < s_.size() && (s_[at_] == '[' || s_.substr(at_, 2) == "->" || (s_[at_] == '.' && at_ + 1 < s_.size() && s_[at_ + 1] != '_'))) return members("(" + v.c + ")");
            return after(Value{"(" + v.c + ")", v.size, false}, "");
        }
        return primary();
    }

    static bool odd(int size) { return size == 3 || size == 5 || size == 6 || size == 7; }
    static std::string mask(int size) { return std::format("0x{:x}ULL", (std::uint64_t{1} << (8 * size)) - 1); }
    static std::string narrow(const Value& v, int offset, int size) { return std::format("__cb_wn({}, {}, {})", v.c, offset, size); }
    static Value resized(const Value& v, int size) {
        if (!v.wide) return {widened(v), size, true};
        return size >= v.size ? Value{v.c, size, true} : Value{std::format("__cb_wx({}, 0, {})", v.c, size), size, true};
    }

    // What follows a value: `._2_10_`, bytes of it (`place`: the address it is at, where it has one).
    Value after(Value v, const std::string& place) {
        while (at_ + 1 < s_.size() && s_[at_] == '.' && s_[at_ + 1] == '_') {
            ++at_;
            const std::string_view w = word_here();
            const auto p = piece(w);
            if (!p || p->second > kWidest) throw Unknown{};
            at_ += w.size();
            if (v.wide) {
                if (p->second > 8) v = {std::format("__cb_wx({}, {}, {})", v.c, p->first, p->second), p->second, true};
                else v = {narrow(v, p->first, p->second), p->second, false};
            } else {
                if (place.empty()) throw Unknown{};
                if (p->second > 8) v = {std::format("__cb_wl((const uint1 *)&{} + {}, {})", place, p->first, p->second), p->second, true};
                else v = {std::format("{}.{}", place, w), p->second, false};   // (written as C by the next pass)
            }
        }
        return v;
    }

    Value primary() {
        space();
        if (at_ < s_.size() && (s_[at_] == '\'' || s_[at_] == '"')) {
            const std::size_t from = at_;
            at_ = past_quoted(s_, at_);
            return {std::string(s_.substr(from, at_ - from)), 0, false};
        }
        std::string w(word_here());
        if (w.empty()) throw Unknown{};
        at_ += w.size();
        // (`3.9e-323`: the sign is the number's)
        if (w[0] >= '0' && w[0] <= '9' && !w.starts_with("0x")) {
            if (at_ < s_.size() && s_[at_] == '.') w += s_[at_++], w += word_here(), at_ += word_here().size();
            if (w.back() == 'e' && at_ + 1 < s_.size() && (s_[at_] == '-' || s_[at_] == '+') && s_[at_ + 1] >= '0' && s_[at_ + 1] <= '9') w += s_[at_++], w += word_here(), at_ += word_here().size();
            return after({w, 0, false}, w);
        }
        const bool called = at_ < s_.size() && s_[at_] == '(';
        if (called) return call(w, arguments(bracketed()));
        if (const auto a = names_.arrays.find(w); a != names_.arrays.end()) {
            if (at_ < s_.size() && s_[at_] == '[') return {w + "[" + of(bracketed()).c + "]", 0, false};
            if (at_ + 1 < s_.size() && s_[at_] == '.' && s_[at_ + 1] == '_') {   // (a narrow part is the variable's own memory)
                const std::size_t back = at_++;
                const std::string_view part = word_here();
                if (const auto p = piece(part); p && p->second <= 8) return at_ += part.size(), Value{w + "." + std::string(part), p->second, false};
                at_ = back;
            }
            return after({std::format("__cb_wl({}, {})", w, a->second), a->second, true}, w);
        }
        if (names_.pointers.contains(w)) {
            if (at_ < s_.size() && s_[at_] == '[') {
                const std::string index = of(bracketed()).c;
                if (at_ < s_.size() && s_[at_] == '[') return {std::format("{}[{}][{}]", w, index, of(bracketed()).c), 0, false};
                return after({std::format("__cb_wl({}[{}], 16)", w, index), 16, true}, std::format("{}[{}]", w, index));
            }
            return {w, 8, false};
        }
        // (a result in two registers taken whole)
        if (names_.pairs.contains(w) && (at_ >= s_.size() || s_[at_] != '.')) return {std::format("__cb_wl(&{}, 16)", w), 16, true};
        // a number, a variable, a member of one
        return members(w);
    }
    Value members(std::string c) {
        for (;;) {
            if (at_ < s_.size() && (s_.substr(at_, 2) == "->" || s_[at_] == '.')) {
                const std::size_t back = at_;
                at_ += s_[at_] == '.' ? 1 : 2;
                const std::string_view w = word_here();
                if (const auto f = wide_field(w)) {
                    c += std::string(s_.substr(back, at_ - back)) + f->first;
                    at_ += w.size();
                    if (at_ < s_.size() && s_[at_] == '[') continue;
                    if (at_ + 1 < s_.size() && s_[at_] == '.' && s_[at_ + 1] == '_') return after({std::format("__cb_wl({}, {})", c, f->second), f->second, true}, c);
                    return {std::format("__cb_wl({}, {})", c, f->second), f->second, true, c};
                }
                at_ = back;
            }
            if (at_ < s_.size() && s_[at_] == '[') c += "[" + of(bracketed()).c + "]";
            else if (s_.substr(at_, 2) == "->") at_ += 2, c += "->" + std::string(word_here()), at_ += word_here().size();
            else if (at_ + 1 < s_.size() && s_[at_] == '.' && word_char(s_[at_ + 1]) && !(s_[at_ + 1] == '_' && word_here_at(at_ + 1))) ++at_, c += "." + std::string(word_here()), at_ += word_here().size();
            else break;
        }
        return after({c, 0, false}, c);
    }
    // Whether `._o_n_` starts at `at`.
    bool word_here_at(std::size_t at) const {
        std::size_t end = at;
        while (end < s_.size() && word_char(s_[end])) ++end;
        return piece(s_.substr(at, end - at)).has_value();
    }

    // The two widths `digits` run together that `fits` takes; the first such.
    template <class Fits>
    static std::pair<int, int> widths(std::string_view digits, const Fits& fits) {
        for (std::size_t k = 1; k < digits.size(); ++k) {
            const int a = text::parse_int<int>(digits.substr(0, k)).value_or(0), b = text::parse_int<int>(digits.substr(k)).value_or(0);
            if (a > 0 && b > 0 && a <= kWidest && b <= kWidest && digits[k] != '0' && fits(a, b)) return {a, b};
        }
        throw Unknown{};
    }

    Value call(const std::string& name, const std::vector<std::string_view>& given) {
        std::vector<Value> args;
        for (const std::string_view g : given) args.push_back(of(g));
        const auto rest = [&](std::string_view f) { return std::string_view(name).substr(f.size()); };
        const auto numbered = [&](std::string_view f) { return name.starts_with(f) && name.size() > f.size() + 1 && text::parse_int<int>(rest(f)).has_value(); };
        if (numbered("SUB") && args.size() == 2) {
            const auto [from, to] = widths(rest("SUB"), [&](int a, int b) { return a > b && (args[0].wide ? a > 8 : true); });
            const auto offset = args[1].c.starts_with("0x") ? text::parse_int<int>(args[1].c.substr(2), 16) : text::parse_int<int>(args[1].c);
            if (!offset) throw Unknown{};
            if (to > 8) return {std::format("__cb_wx({}, {}, {})", widened(args[0]), *offset, to), to, true};
            if (from > 8) return {odd(to) ? narrow({widened(args[0]), from, true}, *offset, to) : std::format("(uint{}){}", to, narrow({widened(args[0]), from, true}, *offset, to)), to, false};
            if (odd(to)) return {std::format("((uint8)({}) >> {} & {})", args[0].c, 8 * *offset, mask(to)), to, false};
            return {std::format("(uint{})((uint8)({}) >> {})", to, args[0].c, 8 * *offset), to, false};
        }
        if ((numbered("ZEXT") || numbered("SEXT")) && args.size() == 1) {
            const auto [from, to] = widths(rest("ZEXT"), [&](int a, int b) { return a < b && (args[0].wide ? a == args[0].size || a > 8 : true); });
            if (to <= 8) return {std::format("{}({})", name, args[0].c), to, false};
            if (args[0].wide) {
                if (name[0] == 'S') throw Unknown{};
                return {args[0].c, to, true};
            }
            return {std::format("__cb_w{}({}, {})", name[0] == 'S' ? "sx" : "zx", args[0].c, from), to, true};
        }
        if (numbered("CONCAT") && args.size() == 2) {
            const auto [high, low] = widths(rest("CONCAT"), [&](int a, int b) { return a + b <= kWidest && (a > 8) == args[0].wide && (b > 8) == args[1].wide; });
            if (high + low <= 8) return {std::format("{}({},{})", name, args[0].c, args[1].c), high + low, false};
            const auto part = [](const Value& v, int size) { return v.wide ? v.c : std::format("__cb_wzx({}, {})", v.c, size); };
            return {std::format("__cb_wcat({}, {}, {})", part(args[0], high), part(args[1], low), low), high + low, true};
        }
        if (kVectorPairs.contains(name) && args.size() == 2) return {std::format("__cb_w_{}({}, {})", name, widened(args[0]), widened(args[1])), 16, true};
        if (kVectorShifts.contains(name) && args.size() == 2) {
            const std::string by = args[1].wide ? narrow(args[1], 0, 8) : args[1].c;
            return {std::format("__cb_w_{}({}, (int)({}))", name, widened(args[0]), by), 16, true};
        }
        if (name == "aesimc" && args.size() == 1) return {std::format("__cb_w_aesimc({})", widened(args[0])), 16, true};
        if (kVectorShuffles.contains(name) && args.size() >= 2 && args.size() <= 3 && !args.back().wide)
            return {std::format("__cb_w_{}({}, (int)({}))", name, widened(args[args.size() - 2]), args.back().c), 16, true};
        std::string list;
        for (const Value& a : args) {
            if (a.wide) throw Unknown{};
            list += (list.empty() ? "" : ",") + a.c;
        }
        return {name + "(" + list + ")", 0, false};
    }

    std::string_view s_;
    const Names& names_;
    std::size_t at_ = 0;
};

// The statement `s` (without its `;`) as C, nullopt where it is none of what this knows or has nothing to change.
std::optional<std::string> statement(const std::string& s, const Names& names) {
    if (!Expression::marked(s, names)) return std::nullopt;
    try {
        if (s.starts_with("return ")) {
            Names here = names;
            here.products = names.always || s.find("(two_words)") != std::string::npos;
            const Value v = Expression(std::string_view(s).substr(7), here).whole();
            if (v.wide) return s.find("(two_words)") == std::string::npos ? std::nullopt : std::optional(std::format("return __cb_wtwo({})", v.c));
            return "return " + v.c;
        }
        // the `=` that is not part of `==`, `<=` ..., outside every bracket
        std::size_t eq = std::string::npos;
        int depth = 0;
        for (std::size_t k = 0; k < s.size() && eq == std::string::npos; ++k) {
            if (s[k] == '(' || s[k] == '[') ++depth;
            else if (s[k] == ')' || s[k] == ']') --depth;
            else if (s[k] == '=' && depth == 0) {
                if ((k + 1 < s.size() && s[k + 1] == '=') || (k > 0 && (s[k - 1] == '!' || s[k - 1] == '<' || s[k - 1] == '>'))) return std::nullopt;
                eq = k;
            }
        }
        if (eq == std::string::npos) return std::nullopt;
        const std::string left(text::trim(std::string_view(s).substr(0, eq)));
        Names here = names;
        // (a product of numbers widened for it, given to a variable, is another pass's)
        here.products = names.always || names.pairs.contains(left) || (s.find("SUB168(") == std::string::npos && s.find("EXT") == std::string::npos);
        const Value v = Expression(text::trim(std::string_view(s).substr(eq + 1)), here).whole();
        // where it goes
        std::string place;
        int size = 0;
        static const std::regex part(R"(^(.+)\._(\d+)_(\d+)_$)"), followed(R"(^\*(\w+)$)"), cast(R"(^\*\(\w+ *\(\*\) *\[16\]\)([^]+)$)"), element(R"(^(\w+)\[([^\[\]]+)\]$)");
        std::smatch m;
        static const std::regex field(R"(^([^]+(?:->|\.)f_[0-9a-f]+)__w(\d+)$)");
        if (const auto a = names.arrays.find(left); a != names.arrays.end()) place = left, size = a->second;
        else if (std::regex_match(left, m, field)) place = m[1].str(), size = text::parse_int<int>(m[2].str()).value_or(0);
        else if (names.pairs.contains(left)) place = "&" + left, size = 16;
        else if (std::regex_match(left, m, part) && text::parse_int<int>(m[3].str()).value_or(0) > 8) {
            const std::string base = m[1].str();
            if (base.find_first_of("(*") != std::string::npos) return std::nullopt;
            place = std::format("(uint1 *)&{} + {}", base, m[2].str()), size = text::parse_int<int>(m[3].str()).value_or(0);
        } else if (std::regex_match(left, m, followed) && names.pointers.contains(m[1].str())) place = m[1].str(), size = 16;
        else if (std::regex_match(left, m, element) && names.pointers.contains(m[1].str())) place = left, size = 16;
        else if (std::regex_match(left, m, cast)) place = std::format("(void *)({})", m[1].str()), size = 16;
        if (size != 0) return std::format("__cb_wst({}, {}, {})", place, size, Expression::widened(v));
        if (v.wide) return std::nullopt;
        return left + " = " + v.c;
    } catch (const Unknown&) {
        return std::nullopt;
    }
}

}  // namespace

std::string_view aes_header() {
    static constexpr std::string_view kText = R"CBR(/* the AES instructions */
static const uint1 __cb_aes_s[256] = {
  99,124,119,123,242,107,111,197,48,1,103,43,254,215,171,118,202,130,201,125,250,89,71,240,173,212,162,175,156,164,114,192,
  183,253,147,38,54,63,247,204,52,165,229,241,113,216,49,21,4,199,35,195,24,150,5,154,7,18,128,226,235,39,178,117,
  9,131,44,26,27,110,90,160,82,59,214,179,41,227,47,132,83,209,0,237,32,252,177,91,106,203,190,57,74,76,88,207,
  208,239,170,251,67,77,51,133,69,249,2,127,80,60,159,168,81,163,64,143,146,157,56,245,188,182,218,33,16,255,243,210,
  205,12,19,236,95,151,68,23,196,167,126,61,100,93,25,115,96,129,79,220,34,42,144,136,70,238,184,20,222,94,11,219,
  224,50,58,10,73,6,36,92,194,211,172,98,145,149,228,121,231,200,55,109,141,213,78,169,108,86,244,234,101,122,174,8,
  186,120,37,46,28,166,180,198,232,221,116,31,75,189,139,138,112,62,181,102,72,3,246,14,97,53,87,185,134,193,29,158,
  225,248,152,17,105,217,142,148,155,30,135,233,206,85,40,223,140,161,137,13,191,230,66,104,65,153,45,15,176,84,187,22
};
static const uint1 __cb_aes_back[256] = {
  82,9,106,213,48,54,165,56,191,64,163,158,129,243,215,251,124,227,57,130,155,47,255,135,52,142,67,68,196,222,233,203,
  84,123,148,50,166,194,35,61,238,76,149,11,66,250,195,78,8,46,161,102,40,217,36,178,118,91,162,73,109,139,209,37,
  114,248,246,100,134,104,152,22,212,164,92,204,93,101,182,146,108,112,72,80,253,237,185,218,94,21,70,87,167,141,157,132,
  144,216,171,0,140,188,211,10,247,228,88,5,184,179,69,6,208,44,30,143,202,63,15,2,193,175,189,3,1,19,138,107,
  58,145,17,65,79,103,220,234,151,242,207,206,240,180,230,115,150,172,116,34,231,173,53,133,226,249,55,232,28,117,223,110,
  71,241,26,113,29,41,197,137,111,183,98,14,170,24,190,27,252,86,62,75,198,210,121,32,154,219,192,254,120,205,90,244,
  31,221,168,51,136,7,199,49,177,18,16,89,39,128,236,95,96,81,127,169,25,181,74,13,45,229,122,159,147,201,156,239,
  160,224,59,77,174,42,245,176,200,235,187,60,131,83,153,97,23,43,4,126,186,119,214,38,225,105,20,99,85,33,12,125
};
static uint1 __cb_aes_mul(uint1 a, int by) { uint1 r = 0; for (; by; by >>= 1) { if (by & 1) r ^= a; a = (uint1)(a << 1 ^ (a >> 7) * 0x1B); } return r; }
/* the columns of `a` mixed by the numbers of the first row (2 3 1 1, or 14 11 13 9 back) */
static __cb_w __cb_aes_mix(__cb_w a, int p, int q, int r, int s) { __cb_w o; int c, i; for (c = 0; c < 16; c += 4) for (i = 0; i < 4; ++i) o.b[c + i] = __cb_aes_mul(a.b[c + i], p) ^ __cb_aes_mul(a.b[c + (i + 1) % 4], q) ^ __cb_aes_mul(a.b[c + (i + 2) % 4], r) ^ __cb_aes_mul(a.b[c + (i + 3) % 4], s); return o; }
static __cb_w __cb_aes_rows(__cb_w a, const uint1 *by, int step) { __cb_w o; int i; for (i = 0; i < 16; ++i) o.b[i] = by[a.b[(i + step * (i % 4) + 16) % 16]]; return o; }
static __cb_w __cb_w_aesenclast(__cb_w a, __cb_w key) { return __cb_wxor(__cb_aes_rows(a, __cb_aes_s, 4), key); }
static __cb_w __cb_w_aesenc(__cb_w a, __cb_w key) { return __cb_wxor(__cb_aes_mix(__cb_aes_rows(a, __cb_aes_s, 4), 2, 3, 1, 1), key); }
static __cb_w __cb_w_aesdeclast(__cb_w a, __cb_w key) { return __cb_wxor(__cb_aes_rows(a, __cb_aes_back, -4), key); }
static __cb_w __cb_w_aesimc(__cb_w a) { return __cb_aes_mix(a, 14, 11, 13, 9); }
static __cb_w __cb_w_aesdec(__cb_w a, __cb_w key) { return __cb_wxor(__cb_w_aesimc(__cb_aes_rows(a, __cb_aes_back, -4)), key); }
static __cb_w __cb_w_aeskeygenassist(__cb_w a, int round) { __cb_w o; int i, k; for (k = 0; k < 2; ++k) for (i = 0; i < 4; ++i) { o.b[8 * k + i] = __cb_aes_s[a.b[8 * k + 4 + i]]; o.b[8 * k + 4 + i] = __cb_aes_s[a.b[8 * k + 4 + (i + 1) % 4]] ^ (i == 0 ? (uint1)round : 0); } return o; }
)CBR";
    return kText;
}

std::string_view wide_header() {
    static constexpr std::string_view kText = R"CBR(/* values of 9 to 16 bytes (a vector register's), which C has no numbers for: sixteen bytes by value, those above the value's own zero */
typedef struct { uint1 b[16]; } __cb_w;
static __cb_w __cb_wl(const void *p, int n) { __cb_w r; int i; for (i = 0; i < 16; ++i) r.b[i] = i < n ? ((const uint1 *)p)[i] : 0; return r; }
static void __cb_wst(void *p, int n, __cb_w v) { int i; for (i = 0; i < n; ++i) ((uint1 *)p)[i] = v.b[i]; }
static __cb_w __cb_wz(uint8 v) { __cb_w r; int i; for (i = 0; i < 16; ++i) r.b[i] = i < 8 ? (uint1)(v >> (8 * i)) : 0; return r; }
static __cb_w __cb_wzx(uint8 v, int n) { __cb_w r = __cb_wz(v); int i; for (i = n; i < 16; ++i) r.b[i] = 0; return r; }
#define __cb_wzx(v, n) (__cb_wzx)((uint8)(v), n)
static __cb_w __cb_wsx(uint8 v, int n) { __cb_w r = (__cb_wzx)(v, n); int i; if (r.b[n - 1] & 0x80) for (i = n; i < 16; ++i) r.b[i] = 0xFF; return r; }
#define __cb_wz(v) (__cb_wz)((uint8)(v))
#define __cb_wsx(v, n) (__cb_wsx)((uint8)(v), n)
/* n bytes from the one at `at`: as a wide value, as a number */
static __cb_w __cb_wx(__cb_w v, int at, int n) { __cb_w r; int i; for (i = 0; i < 16; ++i) r.b[i] = i < n && at + i < 16 ? v.b[at + i] : 0; return r; }
static uint8 __cb_wn(__cb_w v, int at, int n) { uint8 r = 0; int i; for (i = 0; i < n && at + i < 16; ++i) r |= (uint8)v.b[at + i] << (8 * i); return r; }
static __cb_w __cb_wcat(__cb_w high, __cb_w low, int n) { int i; for (i = n; i < 16; ++i) low.b[i] = high.b[i - n]; return low; }
static __cb_w __cb_wand(__cb_w a, __cb_w b) { int i; for (i = 0; i < 16; ++i) a.b[i] &= b.b[i]; return a; }
static __cb_w __cb_wor(__cb_w a, __cb_w b) { int i; for (i = 0; i < 16; ++i) a.b[i] |= b.b[i]; return a; }
static __cb_w __cb_wxor(__cb_w a, __cb_w b) { int i; for (i = 0; i < 16; ++i) a.b[i] ^= b.b[i]; return a; }
static __cb_w __cb_wnot(__cb_w a, int n) { int i; for (i = 0; i < n; ++i) a.b[i] = (uint1)~a.b[i]; return a; }
static __cb_w __cb_wadd(__cb_w a, __cb_w b) { unsigned carry = 0; int i; for (i = 0; i < 16; ++i) { carry += a.b[i] + (unsigned)b.b[i]; a.b[i] = (uint1)carry; carry >>= 8; } return a; }
static __cb_w __cb_wmul(__cb_w a, __cb_w b) { __cb_w r; int i, k; for (i = 0; i < 16; ++i) r.b[i] = 0; for (i = 0; i < 16; ++i) { unsigned carry = 0; for (k = 0; i + k < 16; ++k) { carry += r.b[i + k] + (unsigned)a.b[i] * b.b[k]; r.b[i + k] = (uint1)carry; carry >>= 8; } } return r; }
/* a / b, a % b (with signs or without) */
static __cb_w __cb_wneg(__cb_w a) { __cb_w one = __cb_wz(1); return __cb_wadd(__cb_wnot(a, 16), one); }
static __cb_w __cb_wdiv(__cb_w a, __cb_w b, int sign, int rest) { __cb_w q = __cb_wz(0), r = __cb_wz(0); int i, k, na = sign && a.b[15] >> 7, nb = sign && b.b[15] >> 7; if (na) a = __cb_wneg(a); if (nb) b = __cb_wneg(b); for (i = 127; i >= 0; --i) { int top = r.b[15] >> 7, less = 0; for (k = 15; k > 0; --k) r.b[k] = (uint1)(r.b[k] << 1 | r.b[k - 1] >> 7); r.b[0] = (uint1)(r.b[0] << 1 | (a.b[i / 8] >> i % 8 & 1)); if (!top) for (k = 15; k >= 0; --k) if (r.b[k] != b.b[k]) { less = r.b[k] < b.b[k]; break; } if (!less) { r = __cb_wadd(r, __cb_wneg(b)); q.b[i / 8] |= (uint1)(1 << i % 8); } } if (rest) return na ? __cb_wneg(r) : r; return na != nb ? __cb_wneg(q) : q; }
#ifdef CB_SYSV
static __cb_w __cb_wpair2(two_words v) { return __cb_wl(&v, 16); }
#define __cb_wpair(v) _Generic((v), two_words: __cb_wpair2, default: (__cb_wz))(v)
static two_words __cb_wtwo(__cb_w v) { two_words r; __cb_wst(&r, 16, v); return r; }
#else
#define __cb_wpair(v) __cb_wz(v)
#endif
static int __cb_weq(__cb_w a, __cb_w b) { int i; for (i = 0; i < 16; ++i) if (a.b[i] != b.b[i]) return 0; return 1; }
/* shifted by `by` bits, in n bytes */
static __cb_w __cb_wshl(__cb_w a, int by, int n) { __cb_w r; int i; for (i = 0; i < 16; ++i) { int k = i - by / 8; unsigned v = k >= 0 && k < n ? a.b[k] : 0, w = k >= 1 && k <= n ? a.b[k - 1] : 0; r.b[i] = i < n ? (uint1)((v << by % 8) | (w >> (8 - by % 8))) : 0; } return r; }
static __cb_w __cb_wshr(__cb_w a, int by, int n) { __cb_w r; int i; for (i = 0; i < 16; ++i) { int k = i + by / 8; unsigned v = k < n ? a.b[k] : 0, w = k + 1 < n ? a.b[k + 1] : 0; r.b[i] = i < n ? (uint1)((v >> by % 8) | (w << (8 - by % 8))) : 0; } return r; }
/* the vector instructions: lanes of 16 or 32 bits read with their sign, results held to a range */
static int __cb_wi2(__cb_w a, int k) { return (short)(a.b[2 * k] | a.b[2 * k + 1] << 8); }
static int __cb_wi4(__cb_w a, int k) { return (int)((unsigned)a.b[4 * k] | (unsigned)a.b[4 * k + 1] << 8 | (unsigned)a.b[4 * k + 2] << 16 | (unsigned)a.b[4 * k + 3] << 24); }
static int __cb_wto(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static __cb_w __cb_w_packssdw(__cb_w a, __cb_w b) { __cb_w r; int i; for (i = 0; i < 8; ++i) { int v = __cb_wto(i < 4 ? __cb_wi4(a, i) : __cb_wi4(b, i - 4), -32768, 32767); r.b[2 * i] = (uint1)v; r.b[2 * i + 1] = (uint1)(v >> 8); } return r; }
static __cb_w __cb_w_packsswb(__cb_w a, __cb_w b) { __cb_w r; int i; for (i = 0; i < 16; ++i) r.b[i] = (uint1)__cb_wto(i < 8 ? __cb_wi2(a, i) : __cb_wi2(b, i - 8), -128, 127); return r; }
static __cb_w __cb_w_packuswb(__cb_w a, __cb_w b) { __cb_w r; int i; for (i = 0; i < 16; ++i) r.b[i] = (uint1)__cb_wto(i < 8 ? __cb_wi2(a, i) : __cb_wi2(b, i - 8), 0, 255); return r; }
#define __cb_w_lanes2(name, expression) static __cb_w __cb_w_##name(__cb_w a, __cb_w b) { __cb_w r; int i; for (i = 0; i < 8; ++i) { int x = __cb_wi2(a, i), y = __cb_wi2(b, i); int v = (int)(expression); r.b[2 * i] = (uint1)v; r.b[2 * i + 1] = (uint1)(v >> 8); } return r; }
#define __cb_w_lanes1(name, expression) static __cb_w __cb_w_##name(__cb_w a, __cb_w b) { __cb_w r; int i; for (i = 0; i < 16; ++i) { int x = a.b[i], y = b.b[i]; r.b[i] = (uint1)(expression); } return r; }
__cb_w_lanes2(pmulhw, (x * y) >> 16)
__cb_w_lanes2(pmulhuw, ((unsigned)(uint2)x * (unsigned)(uint2)y) >> 16)
__cb_w_lanes2(pmullw, x * y)
__cb_w_lanes2(psubusw, __cb_wto((uint2)x - (uint2)y, 0, 65535))
__cb_w_lanes2(paddusw, __cb_wto((uint2)x + (uint2)y, 0, 65535))
__cb_w_lanes2(psubsw, __cb_wto(x - y, -32768, 32767))
__cb_w_lanes2(paddsw, __cb_wto(x + y, -32768, 32767))
__cb_w_lanes2(pavgw, ((uint2)x + (uint2)y + 1) >> 1)
__cb_w_lanes2(pmaxsw, x > y ? x : y)
__cb_w_lanes2(pminsw, x < y ? x : y)
__cb_w_lanes1(psubusb, __cb_wto(x - y, 0, 255))
__cb_w_lanes1(paddusb, __cb_wto(x + y, 0, 255))
__cb_w_lanes1(psubsb, __cb_wto((signed char)x - (signed char)y, -128, 127))
__cb_w_lanes1(paddsb, __cb_wto((signed char)x + (signed char)y, -128, 127))
__cb_w_lanes1(pavgb, (x + y + 1) >> 1)
__cb_w_lanes1(pmaxub, x > y ? x : y)
__cb_w_lanes1(pminub, x < y ? x : y)
static __cb_w __cb_w_pmuludq(__cb_w a, __cb_w b) { __cb_w r; int i, k; for (i = 0; i < 16; i += 8) { uint8 v = __cb_wn(a, i, 4) * __cb_wn(b, i, 4); for (k = 0; k < 8; ++k) r.b[i + k] = (uint1)(v >> (8 * k)); } return r; }
static __cb_w __cb_w_pshufb(__cb_w a, __cb_w b) { return __cb_wl(pshufb(a.b, b.b), 16); }
static __cb_w __cb_w_pmaddwd(__cb_w a, __cb_w b) { return __cb_wl(pmaddwd(a.b, b.b), 16); }
static __cb_w __cb_w_psadbw(__cb_w a, __cb_w b) { return __cb_wl(psadbw(a.b, b.b), 16); }
static __cb_w __cb_w_pmaddubsw(__cb_w a, __cb_w b) { return __cb_wl(pmaddubsw(a.b, b.b), 16); }
static __cb_w __cb_w_psraw(__cb_w a, int by) { return __cb_wl(psraw(a.b, by), 16); }
static __cb_w __cb_w_psrad(__cb_w a, int by) { return __cb_wl(psrad(a.b, by), 16); }
static __cb_w __cb_w_psrlw(__cb_w a, int by) { return __cb_wl(psrlw(a.b, by), 16); }
static __cb_w __cb_w_psrld(__cb_w a, int by) { return __cb_wl(psrld(a.b, by), 16); }
static __cb_w __cb_w_psrlq(__cb_w a, int by) { return __cb_wl(psrlq(a.b, by), 16); }
static __cb_w __cb_w_psllw(__cb_w a, int by) { return __cb_wl(psllw(a.b, by), 16); }
static __cb_w __cb_w_pslld(__cb_w a, int by) { return __cb_wl(pslld(a.b, by), 16); }
static __cb_w __cb_w_psllq(__cb_w a, int by) { return __cb_wl(psllq(a.b, by), 16); }
static __cb_w __cb_w_pshuflw(__cb_w a, int order) { __cb_w r = a; int i; for (i = 0; i < 4; ++i) { int k = order >> (2 * i) & 3; r.b[2 * i] = a.b[2 * k]; r.b[2 * i + 1] = a.b[2 * k + 1]; } return r; }
static __cb_w __cb_w_pshufhw(__cb_w a, int order) { __cb_w r = a; int i; for (i = 0; i < 4; ++i) { int k = order >> (2 * i) & 3; r.b[8 + 2 * i] = a.b[8 + 2 * k]; r.b[9 + 2 * i] = a.b[9 + 2 * k]; } return r; }
static __cb_w __cb_w_pshufd(__cb_w a, int order) { __cb_w r; int i, j; for (i = 0; i < 4; ++i) for (j = 0; j < 4; ++j) r.b[4 * i + j] = a.b[4 * (order >> (2 * i) & 3) + j]; return r; }
typedef union { __cb_w w; float f[4]; double d[2]; } __cb_wf;
#define __cb_w_floats(name, part, count, expression) static __cb_w __cb_w_##name(__cb_w a, __cb_w b) { __cb_wf x, y; int i; x.w = a; y.w = b; for (i = 0; i < count; ++i) x.part[i] = expression; return x.w; }
#define __cb_w_both(name, operation) __cb_w_floats(name##ps, f, 4, x.f[i] operation y.f[i]) __cb_w_floats(name##pd, d, 2, x.d[i] operation y.d[i])
__cb_w_both(add, +)
__cb_w_both(sub, -)
__cb_w_both(mul, *)
__cb_w_both(div, /)
__cb_w_floats(minps, f, 4, x.f[i] < y.f[i] ? x.f[i] : y.f[i])
__cb_w_floats(maxps, f, 4, x.f[i] > y.f[i] ? x.f[i] : y.f[i])
__cb_w_floats(minpd, d, 2, x.d[i] < y.d[i] ? x.d[i] : y.d[i])
__cb_w_floats(maxpd, d, 2, x.d[i] > y.d[i] ? x.d[i] : y.d[i])
)CBR";
    return kText;
}

namespace {

// `text` with each of its structures' fields that `fields` names marked with its width.
std::string with_fields_marked(const std::string& text, const std::map<std::string, int>& fields) {
    std::map<std::string, std::string> type_of;
    static const std::regex variable(R"([\n(,]\s*(\w+) \**(\w+)(?: ?\[\d+\])?(?=[;,)]))"), member(R"((->|\.)(f_[0-9a-f]+)\b)"), cast(R"(^\(\((\w+) \*\))");
    for (auto it = std::sregex_iterator(text.begin(), text.end(), variable); it != std::sregex_iterator(); ++it) type_of.try_emplace((*it)[2].str(), (*it)[1].str());
    std::string out;
    std::size_t at = 0;
    for (auto it = std::sregex_iterator(text.begin(), text.end(), member); it != std::sregex_iterator(); ++it) {
        // what stands before it: a variable (with an index), or `((S *)...)`
        std::size_t k = static_cast<std::size_t>(it->position());
        const auto back_over = [&](char open, char close) {
            for (int depth = 0; k > 0;) {
                --k;
                if (text[k] == close) ++depth;
                else if (text[k] == open && --depth == 0) return;
            }
        };
        if (k > 0 && text[k - 1] == ']') back_over('[', ']');
        std::string type;
        if (k > 0 && text[k - 1] == ')') {
            back_over('(', ')');
            std::smatch m;
            const std::string from = text.substr(k, 120);
            if (std::regex_search(from, m, cast)) type = m[1].str();
        } else {
            const std::size_t end = k;
            while (k > 0 && word_char(text[k - 1])) --k;
            if (const auto t = type_of.find(text.substr(k, end - k)); t != type_of.end() && (k == 0 || (text[k - 1] != '.' && text[k - 1] != '>'))) type = t->second;
        }
        const auto f = fields.find(type + "." + (*it)[2].str());
        if (f == fields.end()) continue;
        const std::size_t end = static_cast<std::size_t>(it->position() + it->length());
        out.append(text, at, end - at);
        out += std::format("__w{}", f->second);
        at = end;
    }
    return out.append(text, at, std::string::npos);
}

}  // namespace

std::string wide_values(const std::string& given, const std::map<std::string, int>& fields, bool products) {
    if (!fields.empty()) {
        static const std::regex mark(R"(\b(f_[0-9a-f]+)__w\d+\b)");
        const std::string marked = with_fields_marked(given, fields);
        if (marked != given) return std::regex_replace(wide_values(marked, {}, products), mark, "$1");
    }
    const std::string& s = given;
    Names names;
    names.always = products;
    static const std::regex with_sign(R"(\b(\w+)(?: = SEXT\d+\(|, 16, __cb_wsx\())");
    if (products)
        for (auto it = std::sregex_iterator(s.begin(), s.end(), with_sign); it != std::sregex_iterator(); ++it) names.negative.insert((*it)[1].str());
    std::string out;
    // the variables: `xunknown1 axVar3 [14];`, `unkbyte10 Var5;` (which is made the first), `xunknown1 (*pauVar2) [16]`
    static const std::regex odd_one(R"(\n(\s+)(unkbyte|unkuint|xunknown)(9|1[0-6]) (\w+);)");
    out = std::regex_replace(s, odd_one, "\n$1xunknown1 $4 [$3];");
    static const std::regex array(R"([\n(,]\s*(\w+) (\w+) \[(\d+)\](?=[;,)]))"), pointer(R"(\b\w+ *\(\*(\w+)\) *\[16\](?=[;,)]))");
    for (auto it = std::sregex_iterator(out.begin(), out.end(), array); it != std::sregex_iterator(); ++it)
        if (const int size = bytes_of((*it)[1].str()) * text::parse_int<int>((*it)[3].str()).value_or(0); size > 8 && size <= kWidest) names.arrays[(*it)[2].str()] = size;
    for (auto it = std::sregex_iterator(out.begin(), out.end(), pointer); it != std::sregex_iterator(); ++it) names.pointers.insert((*it)[1].str());
    static const std::regex pair(R"(\n\s*two_words (\w+);)");
    for (auto it = std::sregex_iterator(out.begin(), out.end(), pair); it != std::sregex_iterator(); ++it) names.pairs.insert((*it)[1].str());
    static const std::regex global(R"(\bax\w*Ram[0-9a-f]{16}\b)");   // (a global read or written as a vector register is: sixteen bytes)
    for (auto it = std::sregex_iterator(out.begin(), out.end(), global); it != std::sregex_iterator(); ++it) names.arrays.emplace(it->str(), 16);

    const std::size_t body = out.find("\n{\n");
    if (body == std::string::npos) return s;
    std::string made = out.substr(0, body + 3);
    bool changed = false;
    // each statement: from the first character after `;`, `{`, `}`, `)` of a condition or a label to its `;`
    std::size_t at = body + 3;
    while (at < out.size()) {
        const std::size_t line = out.find_first_not_of(" \n\r\t", at);
        if (line == std::string::npos) break;
        made.append(out, at, line - at);
        at = line;
        if (out.compare(at, 2, "/*") == 0) {
            const std::size_t end = out.find("*/", at);
            const std::size_t to = end == std::string::npos ? out.size() : end + 2;
            made.append(out, at, to - at);
            at = to;
            continue;
        }
        // a heading (`if (...)`, `while (...)`, `else`, `do`, a label, a brace) ends here; its condition is an expression of its own
        static const std::regex heading(R"(^(?:\{|\}|else\b|do\b|(?:case [^:\n]+|default|[A-Za-z_]\w*):(?!:)))");
        std::smatch h;
        const std::string near = out.substr(at, 120);
        if (std::regex_search(near, h, heading)) {
            made += h.str();
            at += static_cast<std::size_t>(h.length());
            continue;
        }
        int depth = 0;
        std::size_t end = at;
        const bool condition = near.starts_with("if (") || near.starts_with("while (") || near.starts_with("while(") || near.starts_with("switch(") || near.starts_with("switch (") ||
                               near.starts_with("for (");
        char quote = 0;
        for (; end < out.size(); ++end) {
            const char c = out[end];
            if (quote != 0) {
                if (c == '\\') ++end;
                else if (c == quote) quote = 0;
                continue;
            }
            if (c == '"' || c == '\'') quote = c;
            else if (c == '(' || c == '[') ++depth;
            else if (c == ')' || c == ']') {
                if (--depth == 0 && condition) break;
            } else if (c == ';' && depth == 0) break;
        }
        if (end >= out.size()) {
            made.append(out, at, std::string::npos);
            at = out.size();
            break;
        }
        std::string one = out.substr(at, end - at);
        if (condition) {
            const std::size_t open = one.find('(');
            const std::string inside = one.substr(open + 1);
            if (!near.starts_with("for (") && Expression::marked(inside, names)) {
                Names here = names;
                here.products = names.always || inside.find("SUB168(") == std::string::npos;
                try {
                    const Value v = Expression(inside, here).whole();
                    if (!v.wide) one = one.substr(0, open + 1) + v.c, changed = true;
                } catch (const Unknown&) {
                }
            }
        } else if (const std::optional<std::string> c = statement(one, names)) {
            one = *c;
            changed = true;
        }
        made += one;
        made += out[end];
        at = end + 1;
    }
    return changed ? made : s;
}

}  // namespace cb::decompile::c_text::internal
