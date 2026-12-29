#include "build/front/source.hpp"

#include <algorithm>
#include <array>

namespace cb::build::front {
namespace {

bool is_digit(char c) { return c >= '0' && c <= '9'; }
bool is_letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '$'; }

struct Written {
    std::string_view text;
    Mark mark;
};
// (the longest first)
constexpr std::array kMarks{
    Written{"<<=", Mark::ShiftLeftAssign}, Written{">>=", Mark::ShiftRightAssign}, Written{"...", Mark::Ellipsis}, Written{"->*", Mark::ArrowStar},
    Written{"->", Mark::Arrow}, Written{"++", Mark::Increment}, Written{"--", Mark::Decrement}, Written{"<<", Mark::ShiftLeft}, Written{">>", Mark::ShiftRight},
    Written{"<=", Mark::LessEqual}, Written{">=", Mark::GreaterEqual}, Written{"==", Mark::Equal}, Written{"!=", Mark::NotEqual}, Written{"&&", Mark::AndAnd},
    Written{"||", Mark::OrOr}, Written{"*=", Mark::StarAssign}, Written{"/=", Mark::SlashAssign}, Written{"%=", Mark::PercentAssign}, Written{"+=", Mark::PlusAssign},
    Written{"-=", Mark::MinusAssign}, Written{"&=", Mark::AmpersandAssign}, Written{"|=", Mark::PipeAssign}, Written{"^=", Mark::CaretAssign}, Written{"##", Mark::HashHash},
    Written{"#@", Mark::HashAt}, Written{"::", Mark::Scope}, Written{".*", Mark::DotStar}, Written{":>", Mark::Based},
    Written{"(", Mark::LeftParenthesis}, Written{")", Mark::RightParenthesis}, Written{"[", Mark::LeftBracket}, Written{"]", Mark::RightBracket}, Written{"{", Mark::LeftBrace},
    Written{"}", Mark::RightBrace}, Written{";", Mark::Semicolon}, Written{",", Mark::Comma}, Written{":", Mark::Colon}, Written{"?", Mark::Question}, Written{".", Mark::Dot},
    Written{"+", Mark::Plus}, Written{"-", Mark::Minus}, Written{"*", Mark::Star}, Written{"/", Mark::Slash}, Written{"%", Mark::Percent}, Written{"&", Mark::Ampersand},
    Written{"|", Mark::Pipe}, Written{"^", Mark::Caret}, Written{"~", Mark::Tilde}, Written{"!", Mark::Not}, Written{"<", Mark::Less}, Written{">", Mark::Greater},
    Written{"=", Mark::Assign}, Written{"#", Mark::Hash},
};

char trigraph(char c) {
    static constexpr std::string_view kFrom = "=(/)'<!>-", kTo = "#[\\]^{|}~";
    const std::size_t at = kFrom.find(c);
    return at == std::string_view::npos ? '\0' : kTo[at];
}

}  // namespace

std::string_view text_of(Mark mark) {
    for (const Written& w : kMarks)
        if (w.mark == mark) return w.text;
    return {};
}

Source::Source(Unit& unit, std::string_view text, std::uint32_t file) : unit_(unit), file_(file) {
    text_.reserve(text.size() + 1);
    std::uint32_t missing = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        char c = text[i];
        std::size_t length = 1;
        if (c == '\x1A') break;     // (the end of a text file of DOS)
        if (c == '?' && i + 2 < text.size() && text[i + 1] == '?')
            if (const char t = trigraph(text[i + 2])) {
                c = t;
                length = 3;
            }
        if (c == '\\') {
            std::size_t n = i + length;
            if (n < text.size() && text[n] == '\r') ++n;
            if (n < text.size() && text[n] == '\n') {
                joins_.emplace_back(text_.size(), ++missing);
                i = n;
                continue;
            }
        }
        i += length - 1;
        if (c == '\r' && i + 1 < text.size() && text[i + 1] == '\n') continue;
        text_ += c == '\r' ? '\n' : c;
    }
    if (text_.empty() || text_.back() != '\n') text_ += '\n';
}

void Source::go(std::size_t count) {
    for (; count > 0 && at_ < text_.size(); --count) {
        while (next_join_ < joins_.size() && joins_[next_join_].first <= at_) {
            ++line_;
            ++next_join_;
            line_start_ = at_;
        }
        if (text_[at_++] == '\n') {
            ++line_;
            line_start_ = at_;
        }
    }
}

bool Source::skip_space() {
    const std::size_t start = at_;
    for (;;) {
        const char c = peek();
        if (c == ' ' || c == '\t' || c == '\f' || c == '\v') {
            go(1);
        } else if (c == '/' && peek(1) == '*') {
            const Position at{file_, line_, static_cast<std::uint32_t>(at_ - line_start_ + 1)};
            const std::size_t end = text_.find("*/", at_ + 2);
            if (end == std::string::npos) unit_.diagnostics.fatal(at, 1071, "unexpected end of file found in comment");
            go(end + 2 - at_);
        } else if ((c == '/' && peek(1) == '/' && (unit_.target.extensions || unit_.target.is_cpp())) || (c == ';' && (assembly_ == Assembly::Line || assembly_ == Assembly::Block))) {
            skip_to_line_end();
        } else {
            return at_ != start;
        }
    }
}

void Source::skip_to_line_end() {
    const std::size_t end = text_.find('\n', at_);
    go((end == std::string::npos ? text_.size() : end) - at_);
}

void Source::leave_line() {
    for (;;) {
        skip_space();
        const char c = peek();
        if (c == '\n' || at_ >= text_.size()) return;
        std::size_t n = 1;
        if (c == '"' || c == '\'')         // (one that does not end takes the rest of the line, a comment's beginning too)
            for (; peek(n) != '\n' && at_ + n < text_.size() && peek(n++) != c;)
                if (peek(n - 1) == '\\' && peek(n) != '\n') ++n;
        go(n);
    }
}

Token Source::made(Token t, std::size_t start) {
    t.text = unit_.arena.name(std::string_view(text_).substr(start, at_ - start));
    if (t.kind != TokenKind::LineEnd) starts_line_ = false;
    return t;
}

Token Source::quoted(Token t, std::size_t start) {
    const char quote = peek();
    std::size_t n = 1;
    for (; peek(n) != quote; ++n) {
        if (peek(n) == '\\' && peek(n + 1) != '\n') ++n;
        else if (peek(n) == '\n' || at_ + n >= text_.size()) {
            // (an apostrophe in a comment of _asm or in a group left out)
            if (!skipping_ && assembly_ == Assembly::No) unit_.diagnostics.error(t.at, 2001, "newline in constant");
            t.kind = TokenKind::Other;
            go(1);
            return made(t, start);
        }
    }
    go(n + 1);
    t.kind = quote == '"' ? TokenKind::Text : TokenKind::Character;
    return made(t, start);
}

Mark Source::mark() {
    const std::string_view rest = std::string_view(text_).substr(at_);
    for (const Written& w : kMarks) {
        if (!rest.starts_with(w.text)) continue;
        if ((w.mark == Mark::Scope || w.mark == Mark::DotStar || w.mark == Mark::ArrowStar) && !unit_.target.is_cpp()) continue;
        if (w.mark == Mark::Based && !(unit_.target.is_16() && unit_.target.extensions)) continue;
        if (w.mark == Mark::HashAt && !unit_.target.extensions) continue;
        return w.mark;
    }
    return Mark::None;
}

void Source::assembly_brace(const Token& t) {
    if (assembly_ == Assembly::Begins) {
        // (`_asm {`, or an instruction that begins with a mark)
        assembly_ = t.is(Mark::LeftBrace) ? Assembly::Block : Assembly::Line;
        braces_ = t.is(Mark::LeftBrace) ? 1 : 0;
    } else if (assembly_ == Assembly::Block) {
        if (t.is(Mark::LeftBrace)) ++braces_;
        if (t.is(Mark::RightBrace) && --braces_ == 0) assembly_ = Assembly::No;
    } else if (assembly_ == Assembly::Line && t.is(Mark::RightBrace)) {
        assembly_ = Assembly::No;           // (`{ __asm nop }`: C goes on behind it)
    }
}

Token Source::next() {
    Token t;
    t.space_before = skip_space();
    t.starts_line = starts_line_;
    while (next_join_ < joins_.size() && joins_[next_join_].first <= at_) {
        ++line_;
        ++next_join_;
        line_start_ = at_;
    }
    t.at = {file_, line_, static_cast<std::uint32_t>(at_ - line_start_ + 1)};
    const std::size_t start = at_;
    if (at_ >= text_.size()) return t;
    const char c = peek();
    if (c == '\n') {
        t.kind = TokenKind::LineEnd;
        go(1);
        starts_line_ = true;
        if (assembly_ == Assembly::Line) assembly_ = Assembly::No;
        if (in_directive_) {
            in_directive_ = false;
            assembly_ = around_;
            braces_ = braces_around_;
        }
        return t;
    }
    if (c == '"' || c == '\'') {
        if (assembly_ == Assembly::Begins) assembly_ = Assembly::Line;
        return quoted(t, start);
    }
    if (c == 'L' && (peek(1) == '"' || peek(1) == '\'')) {
        go(1);
        return quoted(t, start);
    }
    if (is_letter(c)) {
        std::size_t n = 1;
        while (is_letter(peek(n)) || is_digit(peek(n))) ++n;
        go(n);
        t.kind = TokenKind::Name;
        t = made(t, start);
        if (assembly_ == Assembly::Begins) assembly_ = Assembly::Line;
        else if (assembly_ == Assembly::No && !skipping_ && (*t.text == "_asm" || *t.text == "__asm")) assembly_ = Assembly::Begins;
        return t;
    }
    if (is_digit(c) || (c == '.' && is_digit(peek(1)))) {
        std::size_t n = 1;
        for (;; ++n) {
            const char d = peek(n);
            if ((d == '+' || d == '-') && (peek(n - 1) == 'e' || peek(n - 1) == 'E') && !(c == '0' && (peek(1) == 'x' || peek(1) == 'X'))) continue;    // (0x1e+1 is a sum to Microsoft C)
            if (!is_letter(d) && !is_digit(d) && d != '.') break;
        }
        go(n);
        t.kind = TokenKind::Number;
        return made(t, start);
    }
    if (const Mark m = mark(); m != Mark::None) {
        go(text_of(m).size());
        t.kind = TokenKind::Mark;
        t.mark = m;
        t = made(t, start);
        if (t.starts_line && m == Mark::Hash) {
            in_directive_ = true;
            around_ = std::exchange(assembly_, Assembly::No);
            braces_around_ = braces_;
        } else if (!skipping_) {
            assembly_brace(t);
        }
        return t;
    }
    go(1);
    t.kind = TokenKind::Other;
    return made(t, start);
}

Token Source::next_header() {
    skip_space();
    if (peek() != '<') return next();
    Token t;
    t.at = {file_, line_, static_cast<std::uint32_t>(at_ - line_start_ + 1)};
    const std::size_t start = at_, end = text_.find_first_of(">\n", at_);
    if (end == std::string::npos || text_[end] == '\n') return next();
    go(end + 1 - at_);
    t.kind = TokenKind::Header;
    return made(t, start);
}

std::string Source::rest_of_line() {
    skip_space();
    const std::size_t start = at_;
    const std::size_t end = std::min(text_.find('\n', at_), text_.size());
    go(end - at_);
    std::string rest = text_.substr(start, end - start);
    while (!rest.empty() && (rest.back() == ' ' || rest.back() == '\t')) rest.pop_back();
    return rest;
}

void Source::rename(std::uint32_t next_line, std::uint32_t file) {
    line_ = next_line;
    file_ = file;
}

Token single_token(Unit& unit, std::string_view text, Position at) {
    const Diagnostics::Silence silence(unit.diagnostics);
    Source source(unit, text, at.file);
    Token first = source.next();
    if (first.kind == TokenKind::LineEnd || first.space_before || first.text == nullptr || first.text->size() != text.size()) return {};
    first.at = at;
    first.starts_line = false;
    return first;
}

}  // namespace cb::build::front
