#include "build/front/preprocessor.hpp"

#include <algorithm>
#include <array>
#include <ctime>
#include <format>
#include <utility>

#include "build/front/literals.hpp"
#include "core/sys.hpp"

namespace cb::build::front {
namespace {

std::string folder_of(const std::string& path) {
    const std::size_t at = path.find_last_of("/\\:");
    return at == std::string::npos ? "" : path.substr(0, at + 1);
}
bool is_absolute(const std::string& path) { return !path.empty() && (path[0] == '/' || path[0] == '\\' || (path.size() > 1 && path[1] == ':')); }
std::string joined(const std::string& folder, const std::string& name) {
    if (folder.empty() || is_absolute(name)) return name;
    return folder.back() == '/' || folder.back() == '\\' || folder.back() == ':' ? folder + name : folder + "/" + name;
}

// How a path is written in a text of C.
std::string as_c_text(std::string_view path) {
    std::string out = "\"";
    for (const char c : path) {
        if (c == '\\' || c == '"') out += '\\';
        out += c;
    }
    return out + '"';
}

constexpr std::array kMonths{"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};

// What stands behind a directive that is complete.
void unexpected_rest(Unit& unit, Position at, std::string_view directive) {
    unit.diagnostics.warning(at, 4067, 1, unit.target.version >= 1000 ? "unexpected tokens following pragma directive - expected a newline" : std::format("unexpected characters following '{}' directive - newline expected", directive));
}

// The value of #if. Numbers have 32 bits in 16-bit code, or 64 when one is written so; in 32-bit code all have 64. (Measured with 1.52c and 2.0.)
class Condition {
public:
    Condition(Unit& unit, const std::vector<Token>& tokens, Position at) : unit_(unit), tokens_(tokens), start_(at) {}

    bool value() {
        const Value v = conditional();
        if (!failed_ && at_ != tokens_.size()) {
            if (tokens_[at_].is(Mark::RightParenthesis)) unit_.diagnostics.fatal(start_, 1012, "unmatched parenthesis : missing '('");
            unexpected_rest(unit_, start_, "#if/#elif");
        }
        return !failed_ && v.bits != 0;
    }

private:
    struct Value {
        std::uint64_t bits = 0;
        bool is_unsigned = false;
        bool is_wide = false;
    };

    bool take(Mark m) {
        if (at_ >= tokens_.size() || !tokens_[at_].is(m)) return false;
        ++at_;
        return true;
    }
    Value fail() {
        if (!failed_) unit_.diagnostics.fatal(start_, 1017, "invalid integer constant expression");
        failed_ = true;
        return {};
    }
    static Value fitted(std::uint64_t bits, bool is_unsigned, bool is_wide) {
        if (!is_wide) bits = is_unsigned ? bits & 0xFFFFFFFFu : static_cast<std::uint64_t>(static_cast<std::int64_t>(static_cast<std::int32_t>(bits)));
        return {bits, is_unsigned, is_wide};
    }

    Value conditional() {
        const Value test = binary(0);
        if (!take(Mark::Question)) return test;
        const bool chosen = test.bits != 0;
        Value a, b;
        {
            const Unread skip(*this, !chosen);
            a = conditional();
        }
        if (!take(Mark::Colon)) return fail();
        {
            const Unread skip(*this, chosen);
            b = conditional();
        }
        return chosen ? a : b;
    }

    // While one is alive, a division by 0 is nobody's fault.
    struct Unread {
        Unread(Condition& c, bool on) : condition(c), before(c.unread_) { c.unread_ = before || on; }
        ~Unread() { condition.unread_ = before; }
        Unread(const Unread&) = delete;
        Unread& operator=(const Unread&) = delete;
        Condition& condition;
        bool before;
    };

    static int strength(Mark m) {
        switch (m) {
        case Mark::OrOr: return 1;
        case Mark::AndAnd: return 2;
        case Mark::Pipe: return 3;
        case Mark::Caret: return 4;
        case Mark::Ampersand: return 5;
        case Mark::Equal: case Mark::NotEqual: return 6;
        case Mark::Less: case Mark::Greater: case Mark::LessEqual: case Mark::GreaterEqual: return 7;
        case Mark::ShiftLeft: case Mark::ShiftRight: return 8;
        case Mark::Plus: case Mark::Minus: return 9;
        case Mark::Star: case Mark::Slash: case Mark::Percent: return 10;
        default: return 0;
        }
    }

    Value binary(int above) {
        Value left = unary();
        while (at_ < tokens_.size() && tokens_[at_].kind == TokenKind::Mark) {
            const Mark m = tokens_[at_].mark;
            const int s = strength(m);
            if (s <= above) break;
            ++at_;
            const bool decided = (m == Mark::AndAnd && left.bits == 0) || (m == Mark::OrOr && left.bits != 0);
            const Unread skip(*this, decided);
            left = worked_out(m, left, binary(s));
        }
        return left;
    }

    Value worked_out(Mark m, Value a, Value b) {
        const bool wide = a.is_wide || b.is_wide, is_unsigned = a.is_unsigned || b.is_unsigned;
        const auto number = [](bool on) { return Value{on ? 1u : 0u, false, false}; };
        if (m == Mark::ShiftLeft || m == Mark::ShiftRight) {
            if (a.is_wide && b.bits > 63) return {a.is_unsigned || m == Mark::ShiftLeft || static_cast<std::int64_t>(a.bits) >= 0 ? 0 : ~std::uint64_t{0}, a.is_unsigned, true};
            const std::uint64_t count = b.bits & (a.is_wide ? 63u : 31u);
            if (m == Mark::ShiftLeft) return fitted(a.bits << count, a.is_unsigned, a.is_wide);
            return fitted(a.is_unsigned ? a.bits >> count : static_cast<std::uint64_t>(static_cast<std::int64_t>(a.bits) >> count), a.is_unsigned, a.is_wide);
        }
        a = fitted(a.bits, is_unsigned, wide);
        b = fitted(b.bits, is_unsigned, wide);
        const auto x = static_cast<std::int64_t>(a.bits), y = static_cast<std::int64_t>(b.bits);
        switch (m) {
        case Mark::OrOr: return number(a.bits != 0 || b.bits != 0);
        case Mark::AndAnd: return number(a.bits != 0 && b.bits != 0);
        case Mark::Pipe: return fitted(a.bits | b.bits, is_unsigned, wide);
        case Mark::Caret: return fitted(a.bits ^ b.bits, is_unsigned, wide);
        case Mark::Ampersand: return fitted(a.bits & b.bits, is_unsigned, wide);
        case Mark::Equal: return number(a.bits == b.bits);
        case Mark::NotEqual: return number(a.bits != b.bits);
        case Mark::Less: return number(is_unsigned ? a.bits < b.bits : x < y);
        case Mark::Greater: return number(is_unsigned ? a.bits > b.bits : x > y);
        case Mark::LessEqual: return number(is_unsigned ? a.bits <= b.bits : x <= y);
        case Mark::GreaterEqual: return number(is_unsigned ? a.bits >= b.bits : x >= y);
        case Mark::Plus: return fitted(a.bits + b.bits, is_unsigned, wide);
        case Mark::Minus: return fitted(a.bits - b.bits, is_unsigned, wide);
        case Mark::Star: return fitted(a.bits * b.bits, is_unsigned, wide);
        default: break;
        }
        if (b.bits == 0) {
            if (!unread_) unit_.diagnostics.error(start_, 2124, "divide or mod by zero");
            return {};
        }
        const bool divides = m == Mark::Slash;
        if (is_unsigned) return fitted(divides ? a.bits / b.bits : a.bits % b.bits, true, wide);
        if (y == -1) return fitted(divides ? 0 - a.bits : 0, false, wide);
        return fitted(static_cast<std::uint64_t>(divides ? x / y : x % y), false, wide);
    }

    Value unary() {
        if (take(Mark::Plus)) return unary();
        if (take(Mark::Minus)) {
            const Value v = unary();
            return fitted(0 - v.bits, v.is_unsigned, v.is_wide);
        }
        if (take(Mark::Tilde)) {
            const Value v = unary();
            return fitted(~v.bits, v.is_unsigned, v.is_wide);
        }
        if (take(Mark::Not)) return {unary().bits == 0 ? 1u : 0u, false, false};
        if (take(Mark::LeftParenthesis)) {
            const Value v = conditional();
            if (!failed_ && !take(Mark::RightParenthesis)) unit_.diagnostics.fatal(start_, 1012, "unmatched parenthesis : missing ')'");
            return v;
        }
        if (at_ >= tokens_.size()) return fail();
        const Token& t = tokens_[at_++];
        if (t.kind == TokenKind::Name) {        // (what is no macro is 0; the parenthesis of what looks like one is said a second time)
            if (at_ < tokens_.size() && tokens_[at_].is(Mark::LeftParenthesis)) unexpected_rest(unit_, start_, "#if/#elif");
            return {};
        }
        if (t.kind == TokenKind::Character) return fitted(static_cast<std::uint64_t>(value_of(unit_, read_characters(unit_, *t.text, t.at), t.at)), false, has_64_bits());
        if (t.kind != TokenKind::Number) return fail();
        const Number n = read_number(unit_, *t.text, t.at);
        if (n.is_floating() || n.type == TypeKind::Error) return fail();
        const bool wide = n.type == TypeKind::Int64 || n.type == TypeKind::UnsignedInt64;
        const bool is_unsigned = n.type == TypeKind::UnsignedInt || n.type == TypeKind::UnsignedLong || n.type == TypeKind::UnsignedInt64;
        return fitted(n.integer, is_unsigned, wide || has_64_bits());
    }
    bool has_64_bits() const { return !unit_.target.is_16(); }

    Unit& unit_;
    const std::vector<Token>& tokens_;
    Position start_;
    std::size_t at_ = 0;
    bool failed_ = false;
    bool unread_ = false;
};

}  // namespace

Preprocessor::Preprocessor(Unit& unit, ReadFile read, std::vector<std::string> include_folders) : unit_(unit), read_(std::move(read)), folders_(std::move(include_folders)) {
    const std::time_t now = std::time(nullptr);
    const std::tm local = sys::local_tm(now);
    date_ = std::format("\"{} {:2} {}\"", kMonths[static_cast<std::size_t>(local.tm_mon)], local.tm_mday, local.tm_year + 1900);
    time_ = std::format("\"{:02}:{:02}:{:02}\"", local.tm_hour, local.tm_min, local.tm_sec);
    define_predefined();
}

void Preprocessor::define_predefined() {
    for (const auto& [name, kind] : {std::pair{"__LINE__", Macro::Kind::Line}, {"__FILE__", Macro::Kind::File}, {"__DATE__", Macro::Kind::Date}, {"__TIME__", Macro::Kind::Time}, {"__TIMESTAMP__", Macro::Kind::TimeStamp}}) {
        auto m = std::make_shared<Macro>();
        m->kind = kind;
        macros_[unit_.arena.name(name)] = std::move(m);
    }
    const Target& t = unit_.target;
    define(std::format("_MSC_VER={}", t.version));
    if (t.is_cpp()) define("__cplusplus=1");
    if (!t.extensions) define("__STDC__=1");
    if (t.char_is_unsigned) define("_CHAR_UNSIGNED=1");
    if (!t.is_16()) {
        define("_WIN32=1");
        if (t.version >= 900) define("_INTEGRAL_MAX_BITS=64");
        define(std::format("_M_IX86={}", std::max(t.processor, 3) * 100));
        if (t.exceptions && t.is_cpp()) define("_CPPUNWIND=1");
        if (t.type_information && t.is_cpp()) define("_CPPRTTI=1");
        return;
    }
    const char model = t.model == Model::Tiny ? 'T' : t.model == Model::Small ? 'S' : t.model == Model::Medium ? 'M' : t.model == Model::Compact ? 'C' : t.model == Model::Large ? 'L' : 'H';
    const char* const processor = t.processor == 0 ? "8086" : "286";
    const std::array names{std::string("I86"), std::string("I86") + model + "M", std::string("I") + processor};
    for (const std::string& n : names) {
        define("_M_" + n + "=1");
        if (t.extensions) define("M_" + n + "=1");
    }
    if (t.model == Model::Huge || t.model == Model::Tiny) {     // (the huge model is the large one too, the tiny one the small one)
        const std::string other = t.model == Model::Huge ? "M_I86LM=1" : "M_I86SM=1";
        define("_" + other);
        if (t.extensions) define(other);
    }
    if (t.is_for_windows) define("_WINDOWS=1");
    if (t.is_library) define("_WINDLL=1");
    define("_MSDOS=1");
    if (t.extensions) define("MSDOS=1");
}

void Preprocessor::define(std::string_view definition) {
    const std::size_t equals = definition.find_first_of("=#");
    const std::string_view name = definition.substr(0, equals), body = equals == std::string_view::npos ? "1" : definition.substr(equals + 1);
    auto m = std::make_shared<Macro>();
    Source source(unit_, body, 0);
    for (Token t = source.next(); t.kind != TokenKind::LineEnd && !t.is_end(); t = source.next()) m->body.push_back(t);
    macros_[unit_.arena.name(name)] = std::move(m);
}
void Preprocessor::undefine_predefined() {
    std::erase_if(macros_, [](const auto& m) { return m.second->kind == Macro::Kind::Written && *m.first != "__cplusplus"; });
}

void Preprocessor::undefine(std::string_view name) { macros_.erase(unit_.arena.name(name)); }

void Preprocessor::open(std::string text, const std::string& path) {
    if (open_.size() > 100) unit_.diagnostics.fatal({}, 1076, "compiler limit : internal heap limit reached; too many include files");
    const std::uint32_t file = unit_.files.add(path);
    open_.push_back({std::make_unique<Source>(unit_, text, file), path, groups_.size(), Guard::Unseen, nullptr});
}

TokenList Preprocessor::run(std::string_view text, const std::string& path) {
    out_ = {};
    unit_.diagnostics.count_with([this] { return out_.tokens.size(); });
    open(std::string(text), path);
    for (;;) {
        const Token t = expanded();
        if (t.kind == TokenKind::LineEnd) continue;
        out_.tokens.push_back(t);
        if (t.is_end()) break;
    }
    open_.clear();
    unit_.diagnostics.count_with(nullptr);
    return std::move(out_);
}

Token Preprocessor::from_source() {
    if (!pushed_.empty()) {
        const Token t = pushed_.back();
        pushed_.pop_back();
        return t;
    }
    Token t = open_.back().source->next();
    if (!t.is_end()) {
        Open& now = open_.back();
        if (t.kind != TokenKind::LineEnd && groups_.size() == now.groups)   // (outside every #if: only the first directive may be there)
            now.guard = now.guard == Guard::Unseen && t.starts_line && t.is(Mark::Hash) ? Guard::Directive : Guard::None;
        return t;
    }
    if (groups_.size() > open_.back().groups) unit_.diagnostics.fatal(groups_.back().at, 1070, "mismatched #if/#endif pair in file '" + open_.back().path + "'");
    if (open_.size() == 1) return t;
    if (open_.back().guard == Guard::Closed) guards_[open_.back().path] = open_.back().guard_name;
    open_.pop_back();
    t.kind = TokenKind::LineEnd;
    return t;
}

Token Preprocessor::raw() {
    while (!frames_.empty()) {
        Frame& f = frames_.back();
        if (f.at < f.tokens.size()) return f.tokens[f.at++];
        if (f.ends_here) return {};
        if (f.macro != nullptr) f.macro->is_busy = false;
        frames_.pop_back();
    }
    for (;;) {
        const Token t = from_source();
        if (!t.starts_line || !t.is(Mark::Hash)) return t;
        directive(t.at);
    }
}

Token Preprocessor::expanded() {
    for (;;) {
        Token t = raw();
        if (t.kind == TokenKind::Comment) return behind_comment();
        if (condition_ && t.kind == TokenKind::Name && *t.text == "defined") return is_defined(t);
        if (t.kind != TokenKind::Name || t.stays) return t;
        const auto it = macros_.find(t.text);
        if (it == macros_.end()) return t;
        const std::shared_ptr<Macro> macro = it->second;
        if (macro->is_busy) {
            t.stays = true;
            return t;
        }
        if (!replace(t, macro)) return t;
    }
}

Token Preprocessor::behind_comment() {
    for (; !frames_.empty(); frames_.pop_back()) {
        Frame& f = frames_.back();
        if (f.ends_here) {
            f.at = f.tokens.size();
            return {};
        }
        if (f.macro != nullptr) f.macro->is_busy = false;
    }
    while (!pushed_.empty())
        if (const Token t = from_source(); t.kind == TokenKind::LineEnd) return t;
    open_.back().source->skip_to_line_end();
    return from_source();
}

// `defined X` and `defined(X)`. Out of a macro, or in what one is given, Microsoft's know only the first; the other is 0 there.
Token Preprocessor::is_defined(Token word) {
    const auto put_back = [&](const Token& t) {
        if (!t.is_end()) --frames_.back().at;       // (raw() leaves the frame that a token came from)
    };
    Token t = raw();
    bool on = false;
    if (t.kind == TokenKind::Name) {
        on = macros_.contains(t.text);
    } else if (t.is(Mark::LeftParenthesis)) {
        const bool is_written_there = frames_.size() == *condition_ + 1;
        t = raw();
        if (t.kind == TokenKind::Name) on = is_written_there && macros_.contains(t.text);
        else {
            unit_.diagnostics.error(word.at, 2004, "expected 'defined(id)'");
            put_back(t);
        }
        t = raw();
        if (!t.is(Mark::RightParenthesis)) {
            unit_.diagnostics.warning(word.at, 4004, 1, "incorrect construction after 'defined'");
            put_back(t);
        }
    } else if (!t.is_end()) {
        unit_.diagnostics.error(word.at, 2003, "expected 'defined id'");
        put_back(t);
    }
    word.kind = TokenKind::Number;
    word.text = unit_.arena.name(on ? "1" : "0");
    return word;
}

// "Tue Dec 29 13:11:43 2026"
std::string Preprocessor::time_stamp() const {
    static constexpr std::array kDays{"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    const auto when = changed_ ? changed_(open_.back().path) : std::nullopt;
    const std::tm t = sys::local_tm(when.value_or(std::time(nullptr)));
    return std::format("\"{} {} {:2} {:02}:{:02}:{:02} {}\"", kDays[static_cast<std::size_t>(t.tm_wday)], kMonths[static_cast<std::size_t>(t.tm_mon)], t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec, t.tm_year + 1900);
}

bool Preprocessor::next_is_parenthesis() {
    // Through the ends of macros and of lines; what was read too early is put back.
    std::vector<Token> ends;
    for (;;) {
        const Token t = raw();
        if (t.is(Mark::LeftParenthesis)) return true;
        if (t.kind == TokenKind::LineEnd) {
            ends.push_back(t);
            continue;
        }
        if (!frames_.empty()) {
            // (raw() leaves a frame that is at its end where it is, and takes away none that gave a token)
            if (!t.is_end()) --frames_.back().at;
            return false;
        }
        pushed_.push_back(t);
        pushed_.insert(pushed_.end(), ends.rbegin(), ends.rend());
        return false;
    }
}

bool Preprocessor::replace(const Token& name, const std::shared_ptr<Macro>& macro) {
    std::vector<Token> tokens;
    const auto one = [&](TokenKind kind, const std::string& text) {
        Token t;
        t.kind = kind;
        t.text = unit_.arena.name(text);
        tokens.push_back(t);
    };
    switch (macro->kind) {
    case Macro::Kind::Line: one(TokenKind::Number, std::to_string(name.at.line)); break;
    case Macro::Kind::File: one(TokenKind::Text, as_c_text(unit_.files.name(name.at.file))); break;
    case Macro::Kind::Date: one(TokenKind::Text, date_); break;
    case Macro::Kind::Time: one(TokenKind::Text, time_); break;
    case Macro::Kind::TimeStamp: one(TokenKind::Text, time_stamp()); break;
    case Macro::Kind::Written:
        if (macro->takes_arguments) {
            if (!next_is_parenthesis()) return false;
            const auto given = arguments(name, *macro);
            if (!given) return true;
            tokens = with_arguments(name, *macro, *given);
        } else {
            tokens = with_arguments(name, *macro, {});
        }
        break;
    }
    for (std::size_t i = 0; i < tokens.size(); ++i) {
        tokens[i].at = name.at;
        tokens[i].starts_line = i == 0 && name.starts_line;
        if (i == 0) tokens[i].space_before = name.space_before;
    }
    macro->is_busy = true;
    frames_.push_back({std::move(tokens), 0, macro, false});
    return true;
}

std::optional<std::vector<std::vector<Token>>> Preprocessor::arguments(const Token& name, const Macro& macro) {
    std::vector<std::vector<Token>> out(1);
    int depth = 0;
    bool space = false;
    for (;;) {
        Token t = raw();
        if (t.is_end()) unit_.diagnostics.fatal(name.at, 1057, "unexpected end of file in macro expansion");
        if (t.kind == TokenKind::LineEnd) {
            space = true;
            continue;
        }
        if (t.is(Mark::RightParenthesis) && depth-- == 0) break;
        if (t.is(Mark::LeftParenthesis)) ++depth;
        if (t.is(Mark::Comma) && depth == 0) {
            out.emplace_back();
            space = false;
            continue;
        }
        t.space_before = t.space_before || space;
        space = false;
        if (t.kind == TokenKind::Name && !t.stays) {
            const auto it = macros_.find(t.text);
            if (it != macros_.end() && it->second->is_busy) t.stays = true;
        }
        out.back().push_back(t);
    }
    if (macro.parameters.empty() && out.size() == 1 && out[0].empty()) out.clear();
    if (out.size() > macro.parameters.size()) unit_.diagnostics.warning(name.at, 4002, 1, "too many actual parameters for macro '" + *name.text + "'");
    if (out.size() < macro.parameters.size() || (out.size() == 1 && out[0].empty())) unit_.diagnostics.warning(name.at, 4003, 1, "not enough actual parameters for macro '" + *name.text + "'");
    out.resize(macro.parameters.size());
    return out;
}

Token Preprocessor::text_of_tokens(const std::vector<Token>& tokens, char quote, Position at) {
    std::string text(1, quote);
    for (std::size_t i = 0; i < tokens.size(); ++i) {
        const Token& t = tokens[i];
        if (i != 0 && t.space_before) text += ' ';
        const bool escapes = t.kind == TokenKind::Text || t.kind == TokenKind::Character;
        for (const char c : *t.text) {
            if (escapes && (c == '"' || c == '\\')) text += '\\';
            text += c;
        }
    }
    Token t;
    t.kind = quote == '"' ? TokenKind::Text : TokenKind::Character;
    t.text = unit_.arena.name(text + quote);
    t.at = at;
    return t;
}

std::vector<Token> Preprocessor::with_arguments(const Token& name, const Macro& macro, const std::vector<std::vector<Token>>& arguments) {
    const auto parameter = [&](const Token& t) -> const std::vector<Token>* {
        if (t.kind != TokenKind::Name) return nullptr;
        const auto it = std::ranges::find(macro.parameters, t.text);
        return it == macro.parameters.end() ? nullptr : &arguments[static_cast<std::size_t>(it - macro.parameters.begin())];
    };
    std::vector<Token> out;
    bool pastes = false;        // `##` stands before
    bool nothing_left = false;  // what stands left of it was an empty argument
    const auto put = [&](const std::vector<Token>& tokens, bool space) {
        const bool pastes_now = pastes && !nothing_left && !out.empty();
        for (std::size_t i = 0; i < tokens.size(); ++i) {
            Token t = tokens[i];
            if (i == 0) {
                t.space_before = space;
                if (pastes_now) {
                    Token both = single_token(unit_, *out.back().text + *t.text, name.at);
                    if (out.back().is(Mark::Slash) && t.is(Mark::Slash) && (unit_.target.extensions || unit_.target.is_cpp())) {
                        both.kind = TokenKind::Comment;
                        both.text = unit_.arena.name("//");
                    }
                    if (!both.is_end()) {
                        const bool before = out.back().space_before;
                        out.back() = both;
                        out.back().space_before = before;
                        continue;
                    }
                    t.space_before = false;
                }
            }
            out.push_back(t);
        }
        nothing_left = tokens.empty() && (!pastes || nothing_left);
        pastes = false;
    };
    for (std::size_t i = 0; i < macro.body.size(); ++i) {
        const Token& t = macro.body[i];
        if (t.is(Mark::HashHash) && i != 0 && i + 1 < macro.body.size()) {
            pastes = true;
            continue;
        }
        if (macro.takes_arguments && (t.is(Mark::Hash) || t.is(Mark::HashAt)) && i + 1 < macro.body.size())
            if (const auto* a = parameter(macro.body[i + 1])) {
                put({text_of_tokens(*a, t.is(Mark::Hash) ? '"' : '\'', name.at)}, t.space_before);
                ++i;
                continue;
            }
        if (const auto* a = macro.takes_arguments ? parameter(t) : nullptr) {
            const bool beside = pastes || (i + 1 < macro.body.size() && macro.body[i + 1].is(Mark::HashHash));
            put(beside ? *a : expand(*a), t.space_before);
            continue;
        }
        put({t}, t.space_before);
    }
    return out;
}

std::vector<Token> Preprocessor::expand(std::vector<Token> tokens) {
    const std::size_t below = frames_.size();
    frames_.push_back({std::move(tokens), 0, nullptr, true});
    std::vector<Token> out;
    for (Token t = expanded(); !t.is_end(); t = expanded()) out.push_back(t);
    frames_.resize(below);
    return out;
}

std::vector<Token> Preprocessor::line() {
    std::vector<Token> out;
    for (;;) {
        const Token t = open_.back().source->next();
        if (t.kind == TokenKind::LineEnd || t.is_end()) return out;
        out.push_back(t);
    }
}

void Preprocessor::directive(Position at) {
    Source& source = *open_.back().source;
    const Token name = source.next();
    if (name.kind == TokenKind::LineEnd || name.is_end()) return;
    if (name.kind == TokenKind::Number) {       // # 12 "file"
        std::vector<Token> rest = line();
        rest.insert(rest.begin(), name);
        return line_directive(std::move(rest), at);
    }
    const std::string& word = *name.text;
    if (word == "define") return define_directive(at);
    if (word == "include") return include_directive(at);
    if (word == "pragma") return pragma_directive(at);
    if (word == "line") return line_directive(line(), at);
    if (word == "if" || word == "ifdef" || word == "ifndef" || word == "elif" || word == "else" || word == "endif") return conditional(word, at);
    if (word == "undef") {
        const std::vector<Token> rest = line();
        const bool has_name = !rest.empty() && rest[0].kind == TokenKind::Name;
        if (has_name) macros_.erase(rest[0].text);
        else unit_.diagnostics.warning(at, 4006, 1, "#undef expected an identifier");
        if (rest.size() > (has_name ? 1u : 0u)) unexpected_rest(unit_, at, "#undef");
        return;
    }
    if (word == "error") return unit_.diagnostics.error(at, 2189, "#error :  " + source.rest_of_line());      // (1.52c to 4.0 read on)
    unit_.diagnostics.fatal(at, 1021, "invalid preprocessor command '" + word + "'");
}

void Preprocessor::define_directive(Position at) {
    std::vector<Token> tokens = line();
    if (tokens.empty() || tokens[0].kind != TokenKind::Name) return unit_.diagnostics.error(at, 2007, "#define syntax");
    const Name name = tokens[0].text;
    auto macro = std::make_shared<Macro>();
    std::size_t i = 1;
    if (i < tokens.size() && tokens[i].is(Mark::LeftParenthesis) && !tokens[i].space_before) {
        macro->takes_arguments = true;
        ++i;
        while (i < tokens.size() && tokens[i].kind == TokenKind::Name) {
            if (std::ranges::find(macro->parameters, tokens[i].text) != macro->parameters.end()) unit_.diagnostics.error(at, 2009, "reuse of macro formal '" + *tokens[i].text + "'");
            macro->parameters.push_back(tokens[i++].text);
            if (i < tokens.size() && tokens[i].is(Mark::Comma) && i + 1 < tokens.size() && tokens[i + 1].kind == TokenKind::Name) ++i;
            else break;
        }
        if (i >= tokens.size() || !tokens[i].is(Mark::RightParenthesis)) return unit_.diagnostics.error(at, 2010, "unexpected token in macro formal-parameter list");
        ++i;
    }
    macro->body.assign(tokens.begin() + static_cast<std::ptrdiff_t>(i), tokens.end());
    if (!macro->body.empty()) macro->body.front().space_before = false;
    if (!macro->body.empty() && macro->body.front().is(Mark::HashHash)) return unit_.diagnostics.error(at, 2160, "'##' cannot occur at the beginning of a macro definition");
    if (!macro->body.empty() && macro->body.back().is(Mark::HashHash)) return unit_.diagnostics.error(at, 2161, "'##' cannot occur at the end of a macro definition");
    if (macro->takes_arguments)
        for (std::size_t k = 0; k < macro->body.size(); ++k)
            if (macro->body[k].is(Mark::Hash) && (k + 1 == macro->body.size() || std::ranges::find(macro->parameters, macro->body[k + 1].text) == macro->parameters.end()))
                return unit_.diagnostics.error(at, 2162, "expected macro formal parameter");
    const auto known = macros_.find(name);
    if (known != macros_.end()) {
        const Macro& old = *known->second;
        const bool same = old.kind == Macro::Kind::Written && old.takes_arguments == macro->takes_arguments && old.parameters == macro->parameters &&
                          std::ranges::equal(old.body, macro->body, [](const Token& a, const Token& b) { return a.text == b.text && a.space_before == b.space_before; });
        if (!same) unit_.diagnostics.warning(at, 4005, 1, "'" + *name + "' : macro redefinition");
    }
    macros_[name] = std::move(macro);
}

void Preprocessor::include_directive(Position at) {
    Source& source = *open_.back().source;
    std::vector<Token> tokens{source.next_header()};
    if (tokens[0].kind == TokenKind::LineEnd || tokens[0].is_end()) return unit_.diagnostics.error(at, 2006, "#include expected a filename, found 'newline'");
    const std::vector<Token> rest = line();
    tokens.insert(tokens.end(), rest.begin(), rest.end());
    if (tokens[0].kind == TokenKind::Name) tokens = expand(std::move(tokens));

    std::string name;
    bool is_quoted = false;
    if (!tokens.empty() && tokens.size() > 1 && (tokens[0].kind == TokenKind::Header || tokens[0].kind == TokenKind::Text)) unexpected_rest(unit_, at, "#include");
    if (!tokens.empty() && tokens[0].kind == TokenKind::Header) {
        name = tokens[0].text->substr(1, tokens[0].text->size() - 2);
    } else if (!tokens.empty() && tokens[0].kind == TokenKind::Text) {
        name = tokens[0].text->substr(1, tokens[0].text->size() - 2);
        is_quoted = true;
    } else if (!tokens.empty() && tokens[0].is(Mark::Less)) {       // (of a macro)
        for (std::size_t i = 1; i < tokens.size() && !tokens[i].is(Mark::Greater); ++i) name += (i > 1 && tokens[i].space_before ? " " : "") + *tokens[i].text;
    } else {
        return unit_.diagnostics.error(at, 2006, "#include expected a filename");
    }

    // A quoted one is looked for beside the file it is named in, then beside those that include that one.
    std::vector<std::string> paths;
    if (is_quoted || is_absolute(name))
        for (auto o = open_.rbegin(); o != open_.rend(); ++o) paths.push_back(joined(folder_of(o->path), name));
    for (const std::string& folder : folders_) paths.push_back(joined(folder, name));
    for (const std::string& path : paths) {
        if (once_.contains(path)) return;
        if (const auto guard = guards_.find(path); guard != guards_.end() && macros_.contains(guard->second)) return;
        if (auto text = read_(path)) return open(std::move(*text), path);
    }
    unit_.diagnostics.fatal(at, 1083, "Cannot open include file: '" + name + "': No such file or directory");
}

void Preprocessor::line_directive(std::vector<Token> tokens, Position at) {
    tokens = expand(std::move(tokens));
    if (tokens.empty() || tokens[0].kind != TokenKind::Number) return unit_.diagnostics.error(at, 2005, "#line expected a line number");
    const Number n = read_number(unit_, *tokens[0].text, at);
    std::uint32_t file = open_.back().source->file();
    if (tokens.size() > 1) {
        if (tokens[1].kind != TokenKind::Text) return unit_.diagnostics.error(at, 2130, "#line expected a string containing the filename");
        file = unit_.files.add(read_characters(unit_, *tokens[1].text, at).bytes);
        if (tokens.size() > 2) unexpected_rest(unit_, at, "#line");
    }
    open_.back().source->rename(static_cast<std::uint32_t>(n.integer), file);
}

void Preprocessor::pragma_directive(Position at) {
    std::vector<Token> tokens = line();
    if (tokens.empty()) return;
    std::vector<Token> rest(tokens.begin() + 1, tokens.end());
    rest = expand(std::move(rest));
    const std::string& word = *tokens[0].text;
    if (word == "once") {
        once_.insert(open_.back().path);
        return;
    }
    if (word == "warning") warning_pragma(rest, at);
    if (word == "message") message_pragma(rest, at);      // (and it stands in what /E writes)
    Pragma p;
    p.at = at;
    p.tokens.push_back(tokens[0]);
    p.tokens.insert(p.tokens.end(), rest.begin(), rest.end());
    Token t;
    t.kind = TokenKind::Pragma;
    t.at = at;
    t.starts_line = true;
    t.value = static_cast<std::uint32_t>(out_.pragmas.size());
    out_.pragmas.push_back(std::move(p));
    out_.tokens.push_back(t);
}

// Texts beside each other are one.
void Preprocessor::message_pragma(const std::vector<Token>& tokens, Position at) {
    if (tokens.empty() || !tokens[0].is(Mark::LeftParenthesis)) {
        unit_.diagnostics.warning(at, 4083, 1, std::format("expected '('; found '{}'", tokens.empty() ? "newline" : *tokens[0].text));
        return unit_.diagnostics.message("");
    }
    std::string text;
    std::size_t i = 1;
    for (; i < tokens.size() && tokens[i].kind == TokenKind::Text; ++i) text += read_characters(unit_, *tokens[i].text, at).bytes;
    if (i < tokens.size() && tokens[i].kind == TokenKind::Name) unit_.diagnostics.warning(at, 4109, 1, "unexpected identifier '" + *tokens[i].text + "'");
    else if (i >= tokens.size() || !tokens[i].is(Mark::RightParenthesis)) unit_.diagnostics.warning(at, 4095, 1, std::format("expected ')'; found '{}'", i >= tokens.size() ? "newline" : *tokens[i].text));
    unit_.diagnostics.message(std::move(text));
}

// (what : numbers; what : numbers): all of it is read first, and nothing is done when it is written wrong.
void Preprocessor::warning_pragma(const std::vector<Token>& tokens, Position at) {
    using Treatment = Diagnostics::Treatment;
    Diagnostics& d = unit_.diagnostics;
    struct Part {
        Token what;
        std::vector<int> numbers;
    };
    std::vector<Part> parts;
    std::size_t i = 0;
    const auto take = [&](Mark m) { return i < tokens.size() && tokens[i].is(m) ? (++i, true) : false; };
    const auto bad = [&] { d.warning(at, 4612, 1, "bad #pragma syntax, pragma ignored"); };
    const auto number = [&](const Token& t) { return static_cast<int>(std::min<std::uint64_t>(read_number(unit_, *t.text, at).integer, 99999)); };
    if (!take(Mark::LeftParenthesis)) return bad();
    if (unit_.target.version >= 1200 && i < tokens.size() && tokens[i].kind == TokenKind::Name) {
        if (*tokens[i].text == "push") return d.push_warnings();
        if (*tokens[i].text == "pop") return d.pop_warnings();
    }
    do {
        if (i >= tokens.size() || (tokens[i].kind != TokenKind::Name && tokens[i].kind != TokenKind::Number)) return bad();
        Part part{tokens[i++], {}};
        if (!take(Mark::Colon)) return bad();
        for (; i < tokens.size() && tokens[i].kind == TokenKind::Number; ++i) part.numbers.push_back(number(tokens[i]));
        if (part.numbers.empty()) return bad();
        parts.push_back(std::move(part));
    } while (take(Mark::Semicolon));
    if (!take(Mark::RightParenthesis)) return bad();
    for (const Part& p : parts) {
        std::optional<Treatment> how;
        int level = 0;
        if (p.what.kind == TokenKind::Number) level = number(p.what);
        else if (*p.what.text == "disable") how = Treatment::Disabled;
        else if (*p.what.text == "once") how = Treatment::Once;
        else if (*p.what.text == "error") how = Treatment::AsError;
        else if (*p.what.text == "default") how = Treatment::Default;
        if (!how && (level < 1 || level > 4)) {
            d.warning(at, 4615, 1, "#pragma warning : unknown user warning type");
            continue;
        }
        for (const int given : p.numbers) {
            constexpr int kFirst = 4001, kFamily = 4000;
            const int kLast = unit_.target.version < 1000 ? 4799 : 4999;
            const int n = given > 0 && given <= kLast - kFamily ? given + kFamily : given;      // (100 is 4100)
            if (unit_.target.is_16() && given > UINT16_MAX) {
                d.warning(at, 4617, 1, "#pragma warning : invalid warning number");
                continue;
            }
            if (n < kFirst || (n > kLast && unit_.target.version < 1200)) d.warning(at, 4616, 1, std::format("#pragma warning : warning number '{}' out of range, must be between '{}' and '{}'", given, kFirst, kLast));
            else if (how) d.treat(n, *how);
            else d.set_level(n, level);
        }
    }
}

bool Preprocessor::condition(std::vector<Token> tokens, Position at) {
    condition_ = frames_.size();
    const std::vector<Token> rest = expand(std::move(tokens));
    condition_.reset();
    return Condition(unit_, rest, at).value();
}

void Preprocessor::conditional(std::string_view name, Position at) {
    Source& source = *open_.back().source;
    if (name.starts_with("if")) {
        const std::vector<Token> tokens = line();
        bool on = false;
        if (name == "if") {
            on = condition(tokens, at);
        } else {
            if (tokens.empty() || tokens[0].kind != TokenKind::Name) unit_.diagnostics.fatal(at, 1016, "#if[n]def expected an identifier");
            on = macros_.contains(tokens[0].text) == (name == "ifdef");
            if (tokens.size() > 1) unexpected_rest(unit_, at, "#" + std::string(name));
            if (Open& now = open_.back(); name == "ifndef" && now.guard == Guard::Directive && groups_.size() == now.groups && tokens.size() == 1) {
                now.guard = Guard::Inside;
                now.guard_name = tokens[0].text;
            }
        }
        groups_.push_back({at, on, on, true, false});
    } else {
        // (a comment's words behind #else and #endif are nobody's business)
        source.set_skipping(true);
        const std::vector<Token> tokens = line();
        source.set_skipping(false);
        if (groups_.size() <= open_.back().groups) unit_.diagnostics.fatal(at, name == "endif" ? 1020 : name == "else" ? 1019 : 1018, "unexpected #" + std::string(name));
        Open& now = open_.back();
        const bool is_guard = now.guard == Guard::Inside && groups_.size() == now.groups + 1;
        if (is_guard) now.guard = name == "endif" ? Guard::Closed : Guard::None;
        if (name == "endif") {
            groups_.pop_back();
            return;
        }
        Group& g = groups_.back();
        if (g.had_else) unit_.diagnostics.fatal(at, name == "else" ? 1019 : 1018, "unexpected #" + std::string(name));
        g.had_else = name == "else";
        g.is_read = !g.was_read && (name == "else" || condition(tokens, at));
        g.was_read = g.was_read || g.is_read;
    }
    if (!groups_.back().is_read) skip_group();
}

// To the #elif, #else or #endif that ends the part; that one is seen to as well.
void Preprocessor::skip_group() {
    Source& source = *open_.back().source;
    source.set_skipping(true);
    int depth = 0;
    for (;;) {
        Token t = source.next();
        if (t.is_end()) unit_.diagnostics.fatal(groups_.back().at, 1070, "mismatched #if/#endif pair in file '" + open_.back().path + "'");
        if (t.starts_line && t.is(Mark::Hash)) {
            const Position at = t.at;
            t = source.next();
            if (t.kind == TokenKind::Name) {
                const std::string& word = *t.text;
                if (word == "if" || word == "ifdef" || word == "ifndef") {
                    ++depth;
                } else if (word == "endif" && depth > 0) {
                    --depth;
                } else if (depth == 0 && (word == "endif" || word == "else" || word == "elif")) {
                    source.set_skipping(false);
                    return conditional(word, at);
                }
            }
        }
        while (t.kind != TokenKind::LineEnd && !t.is_end()) {
            source.leave_line();
            t = source.next();
        }
    }
}

std::string text_of(const Unit& unit, const TokenList& list, bool with_lines) {
    std::string out;
    std::uint32_t file = UINT32_MAX, line = 0;
    for (const Token& t : list.tokens) {
        if (t.is_end()) break;
        if (t.at.file != file || t.at.line < line || t.at.line > line + 8) {
            if (!out.empty() && out.back() != '\n') out += '\n';
            if (with_lines) out += std::format("#line {} {}\n", t.at.line, as_c_text(unit.files.name(t.at.file)));
            file = t.at.file;
            line = t.at.line;
        }
        for (; line < t.at.line; ++line) out += '\n';
        if (t.kind == TokenKind::Pragma) {
            if (!out.empty() && out.back() != '\n') out += '\n';
            out += "#pragma";
            for (const Token& p : list.pragmas[t.value].tokens) out += " " + *p.text;
            out += '\n';
            ++line;
            continue;
        }
        if (!out.empty() && out.back() != '\n' && t.space_before) out += ' ';
        out += *t.text;
    }
    return out + '\n';
}

}  // namespace cb::build::front
