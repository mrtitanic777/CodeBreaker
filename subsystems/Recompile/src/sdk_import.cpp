#include "recompile/sdk_import.hpp"

#include <algorithm>
#include <cctype>
#include <format>
#include <functional>
#include <optional>
#include <set>

#include <nlohmann/json.hpp>

#include "base/config.hpp"
#include "core/crypto.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/log.hpp"
#include "symbols/libraries/coff.hpp"

namespace cb::recompile::sdk_import {

namespace {

namespace stdfs = std::filesystem;
namespace coff = cb::symbols::libraries::coff;

// ================================================================================================================
// Tokens
// ================================================================================================================

enum class Kind { Ident, Number, Punct, String, Pack };
struct Token {
    Kind kind;
    std::string text;
};
using Tokens = std::vector<Token>;

bool ident_start(char c) { return std::isalpha(static_cast<unsigned char>(c)) || c == '_' || c == '$'; }
bool ident_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '$'; }

// Comments out (a block comment keeps its line breaks), line continuations joined; strings kept.
std::string strip_comments(std::string_view in) {
    std::string out;
    out.reserve(in.size());
    for (std::size_t i = 0; i < in.size();) {
        const char c = in[i];
        if (c == '\\' && i + 1 < in.size() && (in[i + 1] == '\n' || (in[i + 1] == '\r' && i + 2 < in.size() && in[i + 2] == '\n'))) {
            i += in[i + 1] == '\n' ? 2 : 3;
            continue;
        }
        if (c == '/' && i + 1 < in.size() && in[i + 1] == '/') {
            while (i < in.size() && in[i] != '\n') i++;
            continue;
        }
        if (c == '/' && i + 1 < in.size() && in[i + 1] == '*') {
            i += 2;
            out += ' ';
            while (i + 1 < in.size() && !(in[i] == '*' && in[i + 1] == '/')) {
                if (in[i] == '\n') out += '\n';
                i++;
            }
            i += 2;
            continue;
        }
        if (c == '"' || c == '\'') {
            out += c;
            i++;
            while (i < in.size() && in[i] != c && in[i] != '\n') {
                if (in[i] == '\\' && i + 1 < in.size()) out += in[i++];
                out += in[i++];
            }
            if (i < in.size() && in[i] == c) out += in[i++];
            continue;
        }
        if (c != '\r') out += c;
        i++;
    }
    return out;
}

Tokens tokenize(std::string_view s) {
    Tokens out;
    static constexpr std::string_view kTwo[] = {"<<", ">>", "<=", ">=", "==", "!=", "&&", "||", "::", "->", "##"};
    for (std::size_t i = 0; i < s.size();) {
        const char c = s[i];
        if (std::isspace(static_cast<unsigned char>(c))) {
            i++;
        } else if (ident_start(c)) {
            std::size_t j = i;
            while (j < s.size() && ident_char(s[j])) j++;
            out.push_back({Kind::Ident, std::string(s.substr(i, j - i))});
            i = j;
        } else if (std::isdigit(static_cast<unsigned char>(c)) || (c == '.' && i + 1 < s.size() && std::isdigit(static_cast<unsigned char>(s[i + 1])))) {
            std::size_t j = i;
            while (j < s.size() && (ident_char(s[j]) || s[j] == '.' ||
                                    ((s[j] == '+' || s[j] == '-') && (s[j - 1] == 'e' || s[j - 1] == 'E') && !(s[i] == '0' && i + 1 < s.size() && (s[i + 1] == 'x' || s[i + 1] == 'X')))))
                j++;
            out.push_back({Kind::Number, std::string(s.substr(i, j - i))});
            i = j;
        } else if (c == '"' || c == '\'') {
            std::size_t j = i + 1;
            while (j < s.size() && s[j] != c) j += s[j] == '\\' ? 2 : 1;
            j = std::min(j + 1, s.size());
            out.push_back({c == '"' ? Kind::String : Kind::Number, std::string(s.substr(i, j - i))});
            i = j;
        } else {
            std::string p(1, c);
            if (i + 1 < s.size())
                for (std::string_view two : kTwo)
                    if (s.substr(i, 2) == two) p = std::string(two);
            out.push_back({Kind::Punct, p});
            i += p.size();
        }
    }
    return out;
}

// An integer literal's value (suffixes u, l, ll, i64 allowed; a character literal); nullopt for a float or anything else.
std::optional<std::int64_t> literal(const std::string& t) {
    if (t.size() >= 3 && t.front() == '\'') {
        if (t[1] != '\\') return static_cast<unsigned char>(t[1]);
        switch (t[2]) {
        case 'n': return 10;
        case 't': return 9;
        case 'r': return 13;
        case '0': return 0;
        case '\\': return '\\';
        case '\'': return '\'';
        default: return std::nullopt;
        }
    }
    std::string s = t;
    while (!s.empty() && (s.back() == 'u' || s.back() == 'U' || s.back() == 'l' || s.back() == 'L')) s.pop_back();
    if (s.size() > 3 && (s.ends_with("i64") || s.ends_with("I64"))) s.resize(s.size() - 3);
    while (!s.empty() && (s.back() == 'u' || s.back() == 'U')) s.pop_back();
    if (s.empty()) return std::nullopt;
    int base = 10;
    std::size_t at = 0;
    if (s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        base = 16;
        at = 2;
    } else if (s.size() > 1 && s[0] == '0') {
        base = 8;
        at = 1;
    }
    std::uint64_t v = 0;
    for (std::size_t i = at; i < s.size(); i++) {
        const char c = s[i];
        int d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else return std::nullopt;
        if (d >= base) return std::nullopt;
        v = v * std::uint64_t(base) + std::uint64_t(d);
    }
    return static_cast<std::int64_t>(v);
}

// ================================================================================================================
// Expressions (#if, #define values, enumerators, array sizes)
// ================================================================================================================

struct Macro {
    bool function = false;
    Tokens body;
    std::vector<std::string> params;   // a function-like macro's
};

class Evaluator {
public:
    Evaluator(const std::map<std::string, Macro>& macros, const std::map<std::string, std::int64_t>& enums, bool preprocessor)
        : macros_(macros), enums_(enums), preprocessor_(preprocessor) {}

    // The size of a named type, for sizeof (C, not the preprocessor): the declarations' layouts.
    using Sizes = std::function<std::optional<std::uint32_t>(const std::string&)>;
    Evaluator& with_sizes(Sizes sizes) {
        sizes_ = std::move(sizes);
        return *this;
    }

    std::optional<std::int64_t> evaluate(const Tokens& t, int depth = 0) {
        if (depth > 32) return std::nullopt;
        const Tokens* saved = t_;
        const std::size_t saved_at = at_;
        const int saved_depth = depth_;
        t_ = &t;
        at_ = 0;
        depth_ = depth;
        bool ok = true;
        std::int64_t v = ternary(ok);
        if (at_ != t.size()) ok = false;
        t_ = saved;
        at_ = saved_at;
        depth_ = saved_depth;
        return ok ? std::optional<std::int64_t>(v) : std::nullopt;
    }

    // An identifier names a value (an enumerator, or a macro whose body evaluates).
    bool has_value(const std::string& name) {
        if (enums_.contains(name)) return true;
        const auto m = macros_.find(name);
        return m != macros_.end() && !m->second.function && evaluate(m->second.body, depth_ + 1).has_value();
    }

private:
    const Token* peek(std::size_t ahead = 0) const { return at_ + ahead < t_->size() ? &(*t_)[at_ + ahead] : nullptr; }
    bool is(std::string_view p, std::size_t ahead = 0) const {
        const Token* t = peek(ahead);
        return t && t->kind == Kind::Punct && t->text == p;
    }

    std::int64_t ternary(bool& ok) {
        const std::int64_t c = binary(0, ok);
        if (!is("?")) return c;
        at_++;
        const std::int64_t a = ternary(ok);
        if (!is(":")) {
            ok = false;
            return 0;
        }
        at_++;
        const std::int64_t b = ternary(ok);
        return c ? a : b;
    }

    static int precedence(const std::string& op) {
        static const std::map<std::string, int> kPrecedence = {{"||", 1}, {"&&", 2}, {"|", 3}, {"^", 4}, {"&", 5}, {"==", 6}, {"!=", 6},
                                                               {"<", 7}, {"<=", 7}, {">", 7}, {">=", 7}, {"<<", 8}, {">>", 8},
                                                               {"+", 9}, {"-", 9}, {"*", 10}, {"/", 10}, {"%", 10}};
        const auto it = kPrecedence.find(op);
        return it == kPrecedence.end() ? -1 : it->second;
    }

    std::int64_t binary(int min, bool& ok) {
        std::int64_t left = unary(ok);
        for (;;) {
            const Token* t = peek();
            if (!t || t->kind != Kind::Punct) return left;
            const int p = precedence(t->text);
            if (p < 0 || p <= min - 1 || p < min) return left;
            const std::string op = t->text;
            at_++;
            const std::int64_t right = binary(p + 1, ok);
            const std::uint64_t ul = std::uint64_t(left), ur = std::uint64_t(right);
            if (op == "||") left = left || right;
            else if (op == "&&") left = left && right;
            else if (op == "|") left = std::int64_t(ul | ur);
            else if (op == "^") left = std::int64_t(ul ^ ur);
            else if (op == "&") left = std::int64_t(ul & ur);
            else if (op == "==") left = left == right;
            else if (op == "!=") left = left != right;
            else if (op == "<") left = left < right;
            else if (op == "<=") left = left <= right;
            else if (op == ">") left = left > right;
            else if (op == ">=") left = left >= right;
            else if (op == "<<") left = right >= 0 && right < 64 ? std::int64_t(ul << right) : 0;
            else if (op == ">>") left = right >= 0 && right < 64 ? std::int64_t(ul >> right) : 0;
            else if (op == "+") left = std::int64_t(ul + ur);
            else if (op == "-") left = std::int64_t(ul - ur);
            else if (op == "*") left = std::int64_t(ul * ur);
            else if (op == "/" || op == "%") {
                if (right == 0) {
                    ok = false;
                    return 0;
                }
                left = op == "/" ? left / right : left % right;
            }
        }
    }

    // ( TYPE ) where TYPE is identifiers (and '*') none of which is a value, followed by an operand.
    bool cast_ahead() {
        std::size_t i = 1;
        bool any = false;
        while (const Token* t = peek(i)) {
            if (t->kind == Kind::Ident) {
                if (has_value(t->text) || t->text == "defined" || t->text == "sizeof") return false;
                any = true;
            } else if (!(t->kind == Kind::Punct && t->text == "*")) {
                break;
            }
            i++;
        }
        if (!any || !is(")", i)) return false;
        const Token* next = peek(i + 1);
        return next && (next->kind == Kind::Number || next->kind == Kind::Ident ||
                        (next->kind == Kind::Punct && (next->text == "(" || next->text == "-" || next->text == "~" || next->text == "!")));
    }

    std::int64_t unary(bool& ok) {
        const Token* t = peek();
        if (!t) {
            ok = false;
            return 0;
        }
        if (t->kind == Kind::Punct) {
            if (t->text == "-" || t->text == "+" || t->text == "~" || t->text == "!") {
                const std::string op = t->text;
                at_++;
                const std::int64_t v = unary(ok);
                return op == "-" ? std::int64_t(0 - std::uint64_t(v)) : op == "~" ? ~v : op == "!" ? !v : v;
            }
            if (t->text == "(") {
                if (cast_ahead()) {
                    while (!is(")")) at_++;
                    at_++;
                    return unary(ok);
                }
                at_++;
                const std::int64_t v = ternary(ok);
                if (!is(")")) {
                    ok = false;
                    return 0;
                }
                at_++;
                return v;
            }
            ok = false;
            return 0;
        }
        at_++;
        if (t->kind == Kind::Number) {
            const auto v = literal(t->text);
            if (!v) ok = false;
            return v.value_or(0);
        }
        if (t->kind != Kind::Ident) {
            ok = false;
            return 0;
        }
        if (preprocessor_ && t->text == "defined") {
            const bool paren = is("(");
            if (paren) at_++;
            const Token* name = peek();
            if (!name || name->kind != Kind::Ident) {
                ok = false;
                return 0;
            }
            at_++;
            if (paren) {
                if (!is(")")) {
                    ok = false;
                    return 0;
                }
                at_++;
            }
            return macros_.contains(name->text) ? 1 : 0;
        }
        if (t->text == "sizeof" && sizes_) return size_of(ok);
        if (const auto e = enums_.find(t->text); e != enums_.end()) return e->second;
        if (const auto m = macros_.find(t->text); m != macros_.end()) {
            if (m->second.function) return call(m->second, ok);
            Evaluator inner(macros_, enums_, preprocessor_);
            inner.sizes_ = sizes_;
            const auto v = inner.evaluate(m->second.body, depth_ + 1);
            if (v) return *v;
            if (!preprocessor_) ok = false;
            return 0;
        }
        if (!preprocessor_) ok = false;
        return 0;   // the preprocessor's unknown identifier
    }

    // A function-like macro's use: its arguments put in for its parameters, the result evaluated.
    std::int64_t call(const Macro& macro, bool& ok) {
        if (!is("(") || macro.body.empty()) {
            ok = false;
            return 0;
        }
        at_++;
        std::vector<Tokens> args(1);
        int level = 0;
        for (;;) {
            const Token* a = peek();
            if (!a) {
                ok = false;
                return 0;
            }
            at_++;
            if (a->kind == Kind::Punct && a->text == "(") level++;
            if (a->kind == Kind::Punct && a->text == ")" && level-- == 0) break;
            if (a->kind == Kind::Punct && a->text == "," && level == 0) args.emplace_back();
            else args.back().push_back(*a);
        }
        if (args.size() == 1 && args[0].empty()) args.clear();
        if (args.size() != macro.params.size()) {
            ok = false;
            return 0;
        }
        Tokens body;
        for (const Token& b : macro.body) {
            if (b.kind == Kind::Punct && (b.text == "#" || b.text == "##")) {
                ok = false;
                return 0;
            }
            const auto p = b.kind == Kind::Ident ? std::find(macro.params.begin(), macro.params.end(), b.text) : macro.params.end();
            if (p == macro.params.end()) {
                body.push_back(b);
                continue;
            }
            body.push_back({Kind::Punct, "("});
            const Tokens& arg = args[std::size_t(p - macro.params.begin())];
            body.insert(body.end(), arg.begin(), arg.end());
            body.push_back({Kind::Punct, ")"});
        }
        Evaluator inner(macros_, enums_, preprocessor_);
        inner.sizes_ = sizes_;
        const auto v = inner.evaluate(body, depth_ + 1);
        if (!v) ok = false;
        return v.value_or(0);
    }

    // sizeof ( TYPE ): a named type (signed / unsigned dropped), or 4 for a pointer.
    std::int64_t size_of(bool& ok) {
        if (!is("(")) {
            ok = false;
            return 0;
        }
        at_++;
        std::string name;
        bool pointer = false;
        while (const Token* t = peek()) {
            if (t->kind == Kind::Punct && t->text == ")") break;
            if (t->kind == Kind::Punct && t->text == "*") pointer = true;
            else if (t->kind == Kind::Ident && t->text != "signed" && t->text != "unsigned" && t->text != "const" &&
                     t->text != "struct" && t->text != "union")
                name = t->text;
            else if (t->kind != Kind::Ident) {
                ok = false;
                return 0;
            }
            at_++;
        }
        if (!is(")")) {
            ok = false;
            return 0;
        }
        at_++;
        if (pointer) return 4;
        if (name.empty()) name = "int";   // `unsigned` alone
        const auto s = sizes_(name);
        if (!s) ok = false;
        return s.value_or(0);
    }

    const std::map<std::string, Macro>& macros_;
    const std::map<std::string, std::int64_t>& enums_;
    bool preprocessor_;
    Sizes sizes_;
    const Tokens* t_ = nullptr;
    std::size_t at_ = 0;
    int depth_ = 0;
};

// ================================================================================================================
// The preprocessor: conditionals, macros, #pragma pack, into one token stream
// ================================================================================================================

class Preprocessor {
public:
    Preprocessor() {
        // The console's compiler's own macros (C, not C++: the headers' C declarations).
        for (const auto& [name, value] : std::initializer_list<std::pair<const char*, const char*>>{
                 {"_XBOX", "1"}, {"_XBOX_VER", "200"}, {"_M_PPCBE", "1"}, {"_M_PPC", "1"}, {"_WIN32", "1"}, {"_MSC_VER", "1600"},
                 {"_INTEGRAL_MAX_BITS", "64"}, {"_MSC_EXTENSIONS", "1"}})
            macros_[name] = Macro{false, tokenize(value)};
    }

    void file(std::string_view text) {
        const std::string clean = strip_comments(text);
        std::size_t start = 0;
        while (start <= clean.size()) {
            std::size_t end = clean.find('\n', start);
            if (end == std::string::npos) end = clean.size();
            line(std::string_view(clean).substr(start, end - start));
            start = end + 1;
        }
        stack_.clear();   // an unbalanced file does not leak into the next
    }

    Tokens& code() { return code_; }
    std::map<std::string, Macro>& macros() { return macros_; }

private:
    struct Conditional {
        bool parent;   // the enclosing state was active
        bool taken;    // a branch has been taken
        bool active;
    };
    bool active() const { return stack_.empty() || stack_.back().active; }

    bool condition(const Tokens& t) {
        std::map<std::string, std::int64_t> none;
        Evaluator e(macros_, none, true);
        const auto v = e.evaluate(t);
        return v.value_or(1) != 0;   // what cannot be evaluated takes its first branch
    }

    void line(std::string_view raw) {
        std::size_t i = 0;
        while (i < raw.size() && (raw[i] == ' ' || raw[i] == '\t')) i++;
        if (i == raw.size()) return;
        if (raw[i] != '#') {
            if (active()) append(tokenize(raw));
            return;
        }
        Tokens t = tokenize(raw.substr(i + 1));
        if (t.empty()) return;
        const std::string directive = t[0].text;
        const Tokens rest(t.begin() + 1, t.end());
        if (directive == "if" || directive == "ifdef" || directive == "ifndef") {
            const bool parent = active();
            bool value = false;
            if (parent) {
                if (directive == "if") value = condition(rest);
                else value = !rest.empty() && (macros_.contains(rest[0].text) == (directive == "ifdef"));
            }
            stack_.push_back({parent, value, parent && value});
        } else if (directive == "elif") {
            if (stack_.empty()) return;
            Conditional& c = stack_.back();
            if (c.taken || !c.parent) c.active = false;
            else c.taken = c.active = condition(rest);
        } else if (directive == "else") {
            if (stack_.empty()) return;
            Conditional& c = stack_.back();
            c.active = c.parent && !c.taken;
            c.taken = true;
        } else if (directive == "endif") {
            if (!stack_.empty()) stack_.pop_back();
        } else if (!active()) {
            return;
        } else if (directive == "define" && !rest.empty() && rest[0].kind == Kind::Ident) {
            // function-like: the name and '(' with nothing between them (the raw text tells)
            const std::size_t name_at = raw.find(rest[0].text, i);
            const std::size_t after = name_at == std::string_view::npos ? std::string_view::npos : name_at + rest[0].text.size();
            const bool function = after != std::string_view::npos && after < raw.size() && raw[after] == '(';
            Macro macro{function, {}, {}};
            std::size_t k = 1;
            if (function) {
                for (k = 2; k < rest.size() && rest[k].text != ")"; k++)
                    if (rest[k].kind == Kind::Ident) macro.params.push_back(rest[k].text);
                k++;
            }
            if (k < rest.size()) macro.body.assign(rest.begin() + std::ptrdiff_t(k), rest.end());
            macros_[rest[0].text] = std::move(macro);
        } else if (directive == "undef" && !rest.empty()) {
            macros_.erase(rest[0].text);
        } else if (directive == "pragma" && !rest.empty() && rest[0].text == "pack") {
            std::string args;
            for (std::size_t k = 1; k < rest.size(); k++)
                if (rest[k].text != "(" && rest[k].text != ")") args += rest[k].text + (rest[k].text == "," ? "" : " ");
            code_.push_back({Kind::Pack, args});
        }
    }

    // Code tokens, with object-like macros that are empty or name types expanded and function-like ones (SAL,
    // DECLSPEC_*) dropped with their arguments.
    void append(const Tokens& in, int depth = 0) {
        for (std::size_t k = 0; k < in.size(); k++) {
            const Token& t = in[k];
            if (t.kind == Kind::Ident && depth < 16) {
                const auto m = macros_.find(t.text);
                if (m != macros_.end()) {
                    if (m->second.function) {
                        if (k + 1 < in.size() && in[k + 1].text == "(") {
                            int level = 0;
                            for (k++; k < in.size(); k++) {
                                if (in[k].text == "(") level++;
                                else if (in[k].text == ")" && --level == 0) break;
                            }
                        }
                        continue;
                    }
                    const bool types = std::all_of(m->second.body.begin(), m->second.body.end(), [](const Token& b) {
                        return b.kind == Kind::Ident || (b.kind == Kind::Punct && b.text == "*");
                    });
                    if (types) {
                        append(m->second.body, depth + 1);
                        continue;
                    }
                }
            }
            code_.push_back(t);
        }
    }

    std::map<std::string, Macro> macros_;
    std::vector<Conditional> stack_;
    Tokens code_;
};

// ================================================================================================================
// Declarations: records, typedefs, enums
// ================================================================================================================

struct TypeRef {
    std::string name;     // a named type ("DWORD", "unsigned long", "_XOVERLAPPED"); empty for an inline record
    int record = -1;      // an inline record's index
};

struct Member {
    TypeRef type;
    std::string name;     // empty: an anonymous struct or union (flattened in)
    int pointers = 0;
    bool function_pointer = false;
    std::vector<Tokens> dims;
    std::optional<Tokens> bits;
};

struct Record {
    bool is_union = false;
    int pack = 8;
    bool valid = true;
    std::vector<Member> members;
};

struct Alias {
    TypeRef type;
    int pointers = 0;
    bool function_pointer = false;
    std::vector<Tokens> dims;
    bool function = false;   // a function type: no size
};

class Declarations {
public:
    Declarations(Tokens tokens, std::map<std::string, Macro>& macros) : t_(std::move(tokens)), macros_(macros) {}

    void parse() {
        std::vector<int> packs;
        int pack = 8;
        for (std::size_t i = 0; i < t_.size();) {
            const Token& t = t_[i];
            if (t.kind == Kind::Pack) {
                apply_pack(t.text, pack, packs);
                i++;
                pack_ = pack;
                continue;
            }
            pack_ = pack;
            if (t.kind == Kind::Ident && t.text == "typedef") {
                const std::size_t end = statement_end(i + 1);
                declaration(i + 1, end, true, nullptr);
                i = end + 1;
            } else if (t.kind == Kind::Ident && (t.text == "struct" || t.text == "union" || t.text == "enum")) {
                const std::size_t end = statement_end(i);
                declaration(i, end, false, nullptr);
                i = end + 1;
            } else if (t.kind == Kind::Ident && (t.text == "class" || t.text == "template" || t.text == "namespace")) {
                i = statement_end(i) + 1;
            } else if (t.kind == Kind::Punct && t.text == "{") {
                i = match(i) + 1;
            } else {
                i++;
            }
        }
    }

    std::map<std::string, std::int64_t>& enums() { return enums_; }
    std::map<std::string, std::int64_t>& enumerators() { return enumerators_; }

    // The size of a named type (a record, a typedef, a primitive), for sizeof.
    std::optional<std::uint32_t> size_of(const std::string& name) {
        const auto s = named(name, 0);
        return s ? std::optional<std::uint32_t>(s->size) : std::nullopt;
    }

    // Every record name with its layout.
    std::map<std::string, Layout> layouts() {
        std::map<std::string, Layout> out;
        for (const auto& [name, index] : named_records_)
            if (const auto l = layout(index, 0)) out[name] = *l;
        for (const auto& [name, alias] : aliases_) {
            if (alias.pointers || alias.function || alias.function_pointer || !alias.dims.empty() || out.contains(name)) continue;
            int index = alias.type.record;
            if (index < 0) {
                const auto r = named_records_.find(alias.type.name);
                if (r == named_records_.end()) continue;
                index = r->second;
            }
            if (const auto l = layout(index, 0)) out[name] = *l;
        }
        return out;
    }

private:
    static void apply_pack(const std::string& args, int& pack, std::vector<int>& packs) {
        std::vector<std::string> parts;
        std::size_t start = 0;
        while (start <= args.size()) {
            std::size_t end = args.find(',', start);
            if (end == std::string::npos) end = args.size();
            std::string part = args.substr(start, end - start);
            while (!part.empty() && part.back() == ' ') part.pop_back();
            while (!part.empty() && part.front() == ' ') part.erase(part.begin());
            parts.push_back(part);
            start = end + 1;
        }
        std::optional<int> number;
        for (const std::string& p : parts)
            if (const auto v = literal(p)) number = int(*v);
        if (!parts.empty() && parts[0] == "push") {
            packs.push_back(pack);
            if (number) pack = *number;
        } else if (!parts.empty() && parts[0] == "pop") {
            if (!packs.empty()) {
                pack = packs.back();
                packs.pop_back();
            }
        } else {
            pack = number.value_or(8);
        }
    }

    std::size_t match(std::size_t open) const {
        int level = 0;
        for (std::size_t i = open; i < t_.size(); i++) {
            if (t_[i].kind != Kind::Punct) continue;
            if (t_[i].text == "{") level++;
            else if (t_[i].text == "}" && --level == 0) return i;
        }
        return t_.size() - 1;
    }

    // The ';' that ends the statement starting at `i` (braces skipped).
    std::size_t statement_end(std::size_t i) const {
        for (; i < t_.size(); i++) {
            if (t_[i].kind != Kind::Punct) continue;
            if (t_[i].text == "{") i = match(i);
            else if (t_[i].text == ";") return i;
        }
        return t_.size() - 1;
    }

    bool punct(std::size_t i, std::string_view p) const { return i < t_.size() && t_[i].kind == Kind::Punct && t_[i].text == p; }
    bool ident(std::size_t i) const { return i < t_.size() && t_[i].kind == Kind::Ident; }

    static bool qualifier(const std::string& s) {
        static const std::set<std::string> kQualifiers = {"const", "volatile", "CONST", "VOLATILE", "extern", "static", "register",
                                                          "inline", "__inline", "__forceinline", "mutable", "__unaligned",
                                                          "UNALIGNED", "__restrict", "__ptr32", "__ptr64", "far", "near",
                                                          "FAR", "NEAR", "__cdecl", "__stdcall", "__fastcall", "WINAPI",
                                                          "NTAPI", "CALLBACK", "APIENTRY", "WINAPIV", "STDMETHODCALLTYPE"};
        return kQualifiers.contains(s);
    }
    static bool primitive_word(const std::string& s) {
        static const std::set<std::string> kWords = {"signed", "unsigned", "short", "long", "int", "char", "float", "double",
                                                     "void", "bool", "_Bool", "wchar_t", "__int8", "__int16", "__int32", "__int64",
                                                     "__wchar_t"};
        return kWords.contains(s);
    }

    // Skips __declspec(...) and qualifiers.
    std::size_t skip_noise(std::size_t i, std::size_t end) const {
        while (i < end && ident(i)) {
            if (t_[i].text == "__declspec" && punct(i + 1, "(")) {
                int level = 0;
                for (i++; i < end; i++) {
                    if (punct(i, "(")) level++;
                    else if (punct(i, ")") && --level == 0) break;
                }
                i++;
            } else if (qualifier(t_[i].text)) {
                i++;
            } else {
                break;
            }
        }
        return i;
    }

    // A type specifier at i: the type, and where its declarators start. nullopt: not one this reader takes.
    std::optional<std::pair<TypeRef, std::size_t>> specifier(std::size_t i, std::size_t end) {
        i = skip_noise(i, end);
        if (!ident(i)) return std::nullopt;
        const std::string& w = t_[i].text;
        if (w == "struct" || w == "union") {
            const bool is_union = w == "union";
            i++;
            i = skip_noise(i, end);
            std::string tag;
            if (ident(i)) tag = t_[i++].text;
            if (punct(i, "{")) {
                const std::size_t close = match(i);
                const int index = record(i + 1, close, is_union);
                if (!tag.empty()) named_records_.insert({tag, index});
                return std::pair{TypeRef{"", index}, close + 1};
            }
            if (tag.empty()) return std::nullopt;
            return std::pair{TypeRef{tag, -1}, i};
        }
        if (w == "enum") {
            i++;
            std::string tag;
            if (ident(i)) tag = t_[i++].text;
            if (punct(i, ":")) {   // a typed enum (C++): its type is not read
                while (i < end && !punct(i, "{") && !punct(i, ";")) i++;
            }
            if (punct(i, "{")) {
                const std::size_t close = match(i);
                enumerators(i + 1, close);
                i = close + 1;
            }
            return std::pair{TypeRef{"enum", -1}, i};
        }
        if (primitive_word(w)) {
            std::vector<std::string> words;
            while (i < end && ident(i) && (primitive_word(t_[i].text) || qualifier(t_[i].text))) {
                if (primitive_word(t_[i].text)) words.push_back(t_[i].text);
                i++;
            }
            return std::pair{TypeRef{primitive(words), -1}, i};
        }
        return std::pair{TypeRef{w, -1}, skip_noise(i + 1, end)};
    }

    static std::string primitive(const std::vector<std::string>& words) {
        int longs = 0;
        bool is_char = false, is_short = false, is_float = false, is_double = false, is_void = false, is_wchar = false, is_bool = false;
        std::string fixed;
        for (const std::string& w : words) {
            if (w == "long") longs++;
            else if (w == "char") is_char = true;
            else if (w == "short") is_short = true;
            else if (w == "float") is_float = true;
            else if (w == "double") is_double = true;
            else if (w == "void") is_void = true;
            else if (w == "wchar_t" || w == "__wchar_t") is_wchar = true;
            else if (w == "bool" || w == "_Bool") is_bool = true;
            else if (w.starts_with("__int")) fixed = w;
        }
        if (is_void) return "void";
        if (is_float) return "float";
        if (is_double) return "double";
        if (is_char) return "char";
        if (is_wchar) return "wchar_t";
        if (is_bool) return "bool";
        if (!fixed.empty()) return fixed;
        if (is_short) return "short";
        if (longs >= 2) return "__int64";
        if (longs == 1) return "long";
        return "int";
    }

    // Declarators from i to end (exclusive): each one's pointers, name, array sizes, bit width.
    std::optional<std::vector<Member>> declarators(std::size_t i, std::size_t end, const TypeRef& type, bool& function) {
        std::vector<Member> out;
        function = false;
        while (i < end) {
            Member m;
            m.type = type;
            for (;;) {
                i = skip_noise(i, end);
                if (punct(i, "*") || punct(i, "&")) {
                    m.pointers++;
                    i++;
                } else {
                    break;
                }
            }
            if (punct(i, "(")) {   // (*name)(...) or (CALLCONV *name)(...)
                i++;
                i = skip_noise(i, end);
                while (punct(i, "*")) {
                    m.function_pointer = true;
                    i++;
                }
                if (!ident(i)) return std::nullopt;
                m.name = t_[i++].text;
                while (i < end && !punct(i, ")")) i++;
                i++;
                if (!m.function_pointer) function = true;
                if (punct(i, "(")) {
                    int level = 0;
                    for (; i < end; i++) {
                        if (punct(i, "(")) level++;
                        else if (punct(i, ")") && --level == 0) break;
                    }
                    i++;
                }
            } else if (ident(i)) {
                m.name = t_[i++].text;
                i = skip_noise(i, end);
                if (punct(i, "(")) {   // a function, not an object
                    function = true;
                    int level = 0;
                    for (; i < end; i++) {
                        if (punct(i, "(")) level++;
                        else if (punct(i, ")") && --level == 0) break;
                    }
                    i++;
                    i = skip_noise(i, end);
                }
            }
            while (punct(i, "[")) {
                Tokens dim;
                int level = 0;
                for (i++; i < end; i++) {
                    if (punct(i, "[")) level++;
                    if (punct(i, "]") && level-- == 0) break;
                    dim.push_back(t_[i]);
                }
                i++;
                m.dims.push_back(dim);
            }
            if (punct(i, ":")) {
                Tokens bits;
                for (i++; i < end && !punct(i, ","); i++) bits.push_back(t_[i]);
                m.bits = bits;
            }
            if (punct(i, "=")) return std::nullopt;   // an initialised object: not a declaration this reader keeps
            out.push_back(m);
            if (punct(i, ",")) {
                i++;
                continue;
            }
            if (i < end) return std::nullopt;
        }
        return out;
    }

    // A declaration (typedef or not) in [i, end).
    void declaration(std::size_t i, std::size_t end, bool is_typedef, std::vector<Member>* members) {
        const auto spec = specifier(i, end);
        if (!spec) {
            if (members) invalid_ = true;
            return;
        }
        bool function = false;
        const auto ds = declarators(spec->second, end, spec->first, function);
        if (!ds) {
            if (members) invalid_ = true;
            return;
        }
        if (members) {
            if (function) {
                invalid_ = true;   // a member function: a C++ class, not laid out here
                return;
            }
            if (ds->empty()) {
                if (spec->first.record >= 0) members->push_back(Member{spec->first, "", 0, false, {}, std::nullopt});   // anonymous
                return;
            }
            for (const Member& m : *ds) members->push_back(m);
            return;
        }
        if (!is_typedef) return;
        for (const Member& m : *ds) {
            if (m.name.empty()) continue;
            Alias a{m.type, m.pointers, m.function_pointer, m.dims, function};
            aliases_.insert({m.name, a});
        }
    }

    int record(std::size_t i, std::size_t end, bool is_union) {
        const int index = int(records_.size());
        records_.push_back(Record{is_union, pack_, true, {}});
        const bool saved_invalid = invalid_;
        invalid_ = false;
        std::vector<Member> members;
        while (i < end) {
            if (t_[i].kind == Kind::Pack) {
                i++;
                continue;
            }
            std::size_t stop = i;
            for (; stop < end; stop++) {
                if (punct(stop, "{")) stop = match(stop);
                else if (punct(stop, ";")) break;
            }
            if (ident(i) && (t_[i].text == "public" || t_[i].text == "private" || t_[i].text == "protected")) {
                invalid_ = true;
            } else if (stop > i) {
                declaration(i, stop, false, &members);
            }
            i = stop + 1;
        }
        records_[index].members = std::move(members);
        records_[index].valid = !invalid_;
        invalid_ = saved_invalid;
        return index;
    }

    void enumerators(std::size_t i, std::size_t end) {
        std::int64_t next = 0;
        while (i < end) {
            if (!ident(i)) {
                i++;
                continue;
            }
            const std::string name = t_[i++].text;
            Tokens value;
            if (punct(i, "=")) {
                int level = 0;
                for (i++; i < end; i++) {
                    if (punct(i, "(")) level++;
                    else if (punct(i, ")")) level--;
                    else if (punct(i, ",") && level == 0) break;
                    value.push_back(t_[i]);
                }
            }
            if (!value.empty()) {
                Evaluator e(macros_, enums_, false);
                const auto v = e.evaluate(value);
                if (!v) {
                    while (i < end && !punct(i, ",")) i++;
                    i++;
                    continue;   // its value is not known, nor the ones counted from it
                }
                next = *v;
            }
            enums_[name] = next;
            enumerators_[name] = next;
            next++;
            if (punct(i, ",")) i++;
        }
    }

    // ---- layout ----

    struct SizeAlign {
        std::uint32_t size, align;
    };

    std::optional<SizeAlign> named(const std::string& name, int depth) {
        if (depth > 32) return std::nullopt;
        static const std::map<std::string, SizeAlign> kPrimitives = {
            {"char", {1, 1}}, {"bool", {1, 1}}, {"short", {2, 2}}, {"wchar_t", {2, 2}}, {"int", {4, 4}}, {"long", {4, 4}},
            {"float", {4, 4}}, {"double", {8, 8}}, {"__int8", {1, 1}}, {"__int16", {2, 2}}, {"__int32", {4, 4}},
            {"__int64", {8, 8}}, {"enum", {4, 4}}, {"__vector4", {16, 16}}};
        if (const auto p = kPrimitives.find(name); p != kPrimitives.end()) return p->second;
        if (const auto r = named_records_.find(name); r != named_records_.end()) {
            if (const auto l = layout(r->second, depth + 1)) return SizeAlign{l->size, l->align};
            return std::nullopt;
        }
        if (const auto a = aliases_.find(name); a != aliases_.end()) {
            const Alias& alias = a->second;
            if (alias.function) return std::nullopt;
            Member m{alias.type, name, alias.pointers, alias.function_pointer, alias.dims, std::nullopt};
            return member(m, depth + 1);
        }
        // Windows' basic types when the headers read do not define them.
        static const std::map<std::string, SizeAlign> kFallback = {
            {"BYTE", {1, 1}}, {"UCHAR", {1, 1}}, {"CHAR", {1, 1}}, {"BOOLEAN", {1, 1}}, {"WORD", {2, 2}}, {"USHORT", {2, 2}},
            {"SHORT", {2, 2}}, {"WCHAR", {2, 2}}, {"DWORD", {4, 4}}, {"ULONG", {4, 4}}, {"LONG", {4, 4}}, {"UINT", {4, 4}},
            {"INT", {4, 4}}, {"BOOL", {4, 4}}, {"HRESULT", {4, 4}}, {"FLOAT", {4, 4}}, {"HANDLE", {4, 4}}, {"PVOID", {4, 4}},
            {"LPVOID", {4, 4}}, {"ULONGLONG", {8, 8}}, {"LONGLONG", {8, 8}}, {"QWORD", {8, 8}}, {"DWORD64", {8, 8}},
            {"UINT64", {8, 8}}, {"ULONG_PTR", {4, 4}}, {"SIZE_T", {4, 4}}, {"NTSTATUS", {4, 4}}};
        if (const auto f = kFallback.find(name); f != kFallback.end()) return f->second;
        return std::nullopt;
    }

    std::optional<SizeAlign> member(const Member& m, int depth) {
        SizeAlign base{4, 4};
        if (m.pointers == 0 && !m.function_pointer) {
            std::optional<SizeAlign> s;
            if (m.type.record >= 0) {
                if (const auto l = layout(m.type.record, depth + 1)) s = SizeAlign{l->size, l->align};
            } else {
                s = named(m.type.name, depth + 1);
            }
            if (!s) return std::nullopt;
            base = *s;
        }
        std::uint64_t count = 1;
        for (const Tokens& d : m.dims) {
            if (d.empty()) {
                count = 0;   // a flexible array member
                continue;
            }
            Evaluator e(macros_, enums_, false);
            e.with_sizes([this](const std::string& name) { return size_of(name); });
            const auto v = e.evaluate(d);
            if (!v || *v < 0) return std::nullopt;
            count *= std::uint64_t(*v);
        }
        return SizeAlign{std::uint32_t(base.size * count), base.align};
    }

    static std::uint32_t align_up(std::uint32_t v, std::uint32_t a) { return a ? (v + a - 1) / a * a : v; }

    std::optional<Layout> layout(int index, int depth) {
        if (depth > 32) return std::nullopt;
        if (const auto c = cache_.find(index); c != cache_.end()) return c->second;
        if (busy_.contains(index)) return std::nullopt;
        busy_.insert(index);
        const std::optional<Layout> l = compute(index, depth);
        busy_.erase(index);
        cache_[index] = l;
        return l;
    }

    std::optional<Layout> compute(int index, int depth) {
        const Record& r = records_[index];
        if (!r.valid || r.members.empty()) return std::nullopt;
        Layout out;
        std::uint32_t offset = 0, max_align = 1, size = 0;
        std::uint32_t unit_size = 0, unit_offset = 0, bits_used = 0;
        auto close_unit = [&] { unit_size = 0; };
        for (const Member& m : r.members) {
            const auto s = member(m, depth + 1);
            if (!s) return std::nullopt;
            const std::uint32_t align = std::max<std::uint32_t>(1, std::min<std::uint32_t>(s->align, std::uint32_t(r.pack)));
            max_align = std::max(max_align, align);
            if (m.bits) {
                Evaluator e(macros_, enums_, false);
                const auto w = e.evaluate(*m.bits);
                if (!w || *w < 0) return std::nullopt;
                if (r.is_union) {
                    if (!m.name.empty()) out.fields.push_back({m.name, 0});
                    size = std::max(size, s->size);
                    continue;
                }
                if (*w == 0) {
                    close_unit();
                    offset = align_up(offset, align);
                    continue;
                }
                if (unit_size == s->size && bits_used + std::uint32_t(*w) <= unit_size * 8) {
                    bits_used += std::uint32_t(*w);
                } else {
                    offset = align_up(offset, align);
                    unit_offset = offset;
                    unit_size = s->size;
                    bits_used = std::uint32_t(*w);
                    offset += s->size;
                }
                if (!m.name.empty()) out.fields.push_back({m.name, unit_offset});
                continue;
            }
            close_unit();
            const std::uint32_t at = r.is_union ? 0 : align_up(offset, align);
            if (m.name.empty() && m.type.record >= 0) {
                if (const auto inner = layout(m.type.record, depth + 1))
                    for (const Field& f : inner->fields) out.fields.push_back({f.name, at + f.offset});
            } else if (!m.name.empty()) {
                out.fields.push_back({m.name, at});
            }
            if (r.is_union) size = std::max(size, s->size);
            else offset = at + s->size;
        }
        out.align = max_align;
        out.size = align_up(r.is_union ? size : offset, max_align);
        return out;
    }

    Tokens t_;
    std::map<std::string, Macro>& macros_;
    std::map<std::string, std::int64_t> enums_, enumerators_;
    std::vector<Record> records_;
    std::map<std::string, int> named_records_;
    std::map<std::string, Alias> aliases_;
    std::map<int, std::optional<Layout>> cache_;
    std::set<int> busy_;
    int pack_ = 8;
    bool invalid_ = false;
};

// ================================================================================================================
// Files
// ================================================================================================================

std::string hex(ByteView bytes) {
    std::string out;
    for (std::uint8_t b : bytes) out += std::format("{:02x}", b);
    return out;
}

// The SDK's version: _XDK_VER in include\xbox\xdk.h.
std::string sdk_version(const stdfs::path& sdk) {
    const stdfs::path xdk = sdk / "include" / "xbox" / "xdk.h";
    std::error_code ec;
    if (!stdfs::is_regular_file(xdk, ec))
        throw FormatError("sdk-import", 0, std::format("{} is not an Xbox 360 SDK (no include\\xbox\\xdk.h)", path_text(sdk)));
    Preprocessor p;
    p.file(fs::read_text(xdk));
    std::map<std::string, std::int64_t> none;
    Evaluator e(p.macros(), none, false);
    const auto it = p.macros().find("_XDK_VER");
    const auto v = it == p.macros().end() ? std::nullopt : e.evaluate(it->second.body);
    if (!v) throw FormatError("sdk-import", 0, std::format("{} names no _XDK_VER", path_text(xdk)));
    return std::to_string(*v);
}

std::vector<stdfs::path> files_with(const stdfs::path& dir, std::string_view extension) {
    std::vector<stdfs::path> out;
    std::error_code ec;
    for (const auto& entry : stdfs::directory_iterator(dir, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        std::string e = entry.path().extension().string();
        std::transform(e.begin(), e.end(), e.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        if (e == extension) out.push_back(entry.path());
    }
    std::sort(out.begin(), out.end());
    return out;
}

// Headers in the order a title's xtl.h brings them in where it can be told (the basic types first), then the rest.
std::vector<stdfs::path> header_order(const stdfs::path& include) {
    std::vector<stdfs::path> all = files_with(include, ".h");
    static constexpr std::string_view kFirst[] = {"xdk.h", "sal.h", "specstrings.h", "excpt.h", "stdarg.h", "ctype.h", "basetsd.h",
                                                  "winerror.h", "winnt.h", "ntdef.h", "windef.h", "winbase.h", "xbox.h", "xtl.h"};
    std::vector<stdfs::path> out;
    for (std::string_view first : kFirst)
        for (const stdfs::path& p : all) {
            std::string name = p.filename().string();
            std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return char(std::tolower(c)); });
            if (name == first) out.push_back(p);
        }
    for (const stdfs::path& p : all)
        if (std::find(out.begin(), out.end(), p) == out.end()) out.push_back(p);
    return out;
}

void write_json(const stdfs::path& path, const nlohmann::ordered_json& j) {
    stdfs::path part = path;
    part += ".part";
    fs::write_text(part, j.dump(1) + "\n");
    stdfs::rename(part, path);
}

}  // namespace

Exports read_exports(const std::vector<ByteView>& libraries) {
    Exports out;
    for (ByteView library : libraries)
        for (const coff::Member& m : coff::members(library)) {
            const auto import = coff::import_by_ordinal(m.body);
            if (!import) continue;
            std::string module = import->dll.substr(0, import->dll.find('@'));   // "xam.xex@21256.0+1861.0": the version off
            std::transform(module.begin(), module.end(), module.begin(), [](unsigned char c) { return char(std::tolower(c)); });
            std::string name = import->symbol;
            if (name.starts_with("__imp_")) name = name.substr(6);
            out[module].insert({import->ordinal, name});
        }
    return out;
}

HeaderFacts read_headers(const std::vector<std::pair<std::string, std::string>>& headers) {
    Preprocessor p;
    for (const auto& [name, text] : headers) p.file(text);
    Declarations d(std::move(p.code()), p.macros());
    d.parse();
    HeaderFacts out;
    out.constants = d.enumerators();
    Evaluator e(p.macros(), d.enums(), false);
    e.with_sizes([&d](const std::string& name) { return d.size_of(name); });
    for (const auto& [name, macro] : p.macros()) {
        if (macro.function || macro.body.empty() || out.constants.contains(name) || name.starts_with("_M_") || name == "_MSC_VER" ||
            name == "_INTEGRAL_MAX_BITS" || name == "_MSC_EXTENSIONS" || name == "_WIN32")
            continue;
        if (const auto v = e.evaluate(macro.body)) out.constants[name] = *v;
    }
    out.structs = d.layouts();
    return out;
}

namespace {

Exports read_libraries(const std::vector<stdfs::path>& libraries) {
    std::vector<Bytes> bytes;
    for (const stdfs::path& p : libraries) bytes.push_back(fs::read_file(p));
    return read_exports(std::vector<ByteView>(bytes.begin(), bytes.end()));
}

HeaderFacts read_header_files(const std::vector<stdfs::path>& headers) {
    std::vector<std::pair<std::string, std::string>> texts;
    for (const stdfs::path& p : headers) texts.emplace_back(p.filename().string(), fs::read_text(p));
    return read_headers(texts);
}

}  // namespace

SdkFacts read_sdk(const stdfs::path& sdk) {
    SdkFacts facts;
    facts.version = sdk_version(sdk);
    facts.exports = read_libraries(files_with(sdk / "lib" / "xbox", ".lib"));
    facts.headers = read_header_files(header_order(sdk / "include" / "xbox"));
    return facts;
}

Summary run(const stdfs::path& sdk, stdfs::path out, const cb::config::Config& config, bool force) {
    Summary summary;
    summary.version = sdk_version(sdk);
    if (out.empty()) out = config.state("xbox360") / ("sdk-" + summary.version);
    summary.out = out;
    const stdfs::path include = sdk / "include" / "xbox";
    const stdfs::path lib = sdk / "lib" / "xbox";
    const std::vector<stdfs::path> headers = header_order(include);
    const std::vector<stdfs::path> libraries = files_with(lib, ".lib");

    // The fingerprint of what is read (each file's name, size and time) and of how: the readers' version, raised when
    // what they make changes.
    constexpr int kReaderVersion = 3;
    std::string listing = std::format("reader {}\nsdk {}\n", kReaderVersion, summary.version);
    std::error_code ec;
    for (const auto* group : {&headers, &libraries})
        for (const stdfs::path& p : *group) {
            const auto size = stdfs::file_size(p, ec);
            const auto time = cb::fs::last_write_time(p, ec).time_since_epoch().count();
            listing += std::format("{}\t{}\t{}\n", p.filename().string(), size, time);
        }
    const std::string fingerprint = hex(crypto::sha256(as_bytes(listing)));
    const stdfs::path manifest = out / "manifest.json";
    if (!force && stdfs::is_regular_file(manifest, ec)) {
        const nlohmann::ordered_json old = nlohmann::ordered_json::parse(fs::read_text(manifest), nullptr, false);
        if (!old.is_discarded() && old.value("fingerprint", "") == fingerprint) {
            summary.cached = true;
            summary.modules = old.value("modules", std::size_t(0));
            summary.exports = old.value("exports", std::size_t(0));
            summary.constants = old.value("constants", std::size_t(0));
            summary.structs = old.value("structs", std::size_t(0));
            return summary;
        }
    }

    const Exports exports = read_libraries(libraries);
    const HeaderFacts facts = read_header_files(headers);

    fs::make_dirs(out);
    nlohmann::ordered_json je = nlohmann::ordered_json::object();
    for (const auto& [module, table] : exports) {
        nlohmann::ordered_json t = nlohmann::ordered_json::object();
        for (const auto& [ordinal, name] : table) t[std::to_string(ordinal)] = name;
        je[module] = t;
        summary.modules++;
        summary.exports += table.size();
    }
    write_json(out / "exports.json", je);
    nlohmann::ordered_json jc = nlohmann::ordered_json::object();
    for (const auto& [name, value] : facts.constants) jc[name] = value;
    write_json(out / "constants.json", jc);
    nlohmann::ordered_json js = nlohmann::ordered_json::object();
    for (const auto& [name, layout] : facts.structs) {
        nlohmann::ordered_json fields = nlohmann::ordered_json::object();
        for (const Field& f : layout.fields) fields[f.name] = f.offset;
        js[name] = {{"size", layout.size}, {"align", layout.align}, {"fields", fields}};
    }
    write_json(out / "structs.json", js);
    summary.constants = facts.constants.size();
    summary.structs = facts.structs.size();
    write_json(manifest, {{"what", "facts read from the user's Xbox 360 SDK by codebreaker xbox sdk-import; local only, never shipped"},
                          {"sdk_version", summary.version},
                          {"fingerprint", fingerprint},
                          {"headers", headers.size()},
                          {"libraries", libraries.size()},
                          {"modules", summary.modules},
                          {"exports", summary.exports},
                          {"constants", summary.constants},
                          {"structs", summary.structs}});
    return summary;
}

cli::Command command(const command::Environment& environment) {
    return cli::Command{
        "x360-sdk-import",
        "facts (export ordinals, constants, structure layouts) read from your Xbox 360 SDK, written to your state folder only",
        {cli::Option{"--sdk", "", "the SDK's folder (default: the setting xbox360_sdk)", cli::Arg::Value, "DIR", ""},
         cli::Option{"--out", "-o", "where to write (default <state>/xbox360/sdk-<version>)", cli::Arg::Value, "DIR", ""},
         cli::Option{"--force", "", "read the SDK again even when nothing in it changed", cli::Arg::Flag, "", ""}},
        [environment](const cli::Args& args) {
            stdfs::path sdk;
            if (const auto given = args.value("sdk"); given && !given->empty()) sdk = fs::from_text(*given);
            else if (const auto setting = environment.config.path("xbox360_sdk")) sdk = *setting;
            if (sdk.empty()) {
                cb::err("No Xbox 360 SDK: set xbox360_sdk (or %XEDK%) or pass --sdk. The runtime works without one, on its clean-room tables.\n");
                return 1;
            }
            stdfs::path out;
            if (const auto given = args.value("out"); given && !given->empty()) out = fs::from_text(*given);
            const Summary s = run(sdk, out, environment.config, args.flag("force"));
            cb::out("Xbox 360 SDK {}: {}{} export ordinals of {} modules, {} constants, {} structures\n  {}\n", s.version,
                    s.cached ? "unchanged since the last import: " : "", s.exports, s.modules, s.constants, s.structs, path_text(s.out));
            return 0;
        },
        {}, "Xbox 360", ""};
}

}  // namespace cb::recompile::sdk_import
