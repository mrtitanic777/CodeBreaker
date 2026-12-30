#include "build/rc/reader.hpp"

#include <algorithm>
#include <array>
#include <utility>

#include "build/rc/script_text.hpp"
#include "core/text.hpp"

namespace cb::build::rc {
namespace {

bool is_digit(char c) { return c >= '0' && c <= '9'; }
bool is_octal(char c) { return c >= '0' && c <= '7'; }
int hex_value(char c) { return is_digit(c) ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }
bool is_blank(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v'; }

// The words of the statements. Those for the kinds of resources are not here: they are read as names.
constexpr std::array kWords{
    std::string_view("ALT"), std::string_view("ASCII"), std::string_view("BEGIN"), std::string_view("BITMAP"), std::string_view("BLOCK"), std::string_view("BUTTON"),
    std::string_view("CAPTION"), std::string_view("CHECKBOX"), std::string_view("CHECKED"), std::string_view("CLASS"), std::string_view("COMBOBOX"),
    std::string_view("CONTROL"), std::string_view("CTEXT"), std::string_view("DEFPUSHBUTTON"), std::string_view("DISCARDABLE"), std::string_view("EDIT"),
    std::string_view("EDITTEXT"), std::string_view("END"), std::string_view("FILEFLAGS"), std::string_view("FILEFLAGSMASK"), std::string_view("FILEOS"),
    std::string_view("FILESUBTYPE"), std::string_view("FILETYPE"), std::string_view("FILEVERSION"), std::string_view("FIXED"), std::string_view("FONT"),
    std::string_view("GRAYED"), std::string_view("GROUPBOX"), std::string_view("HELP"), std::string_view("ICON"), std::string_view("IMPURE"), std::string_view("INACTIVE"),
    std::string_view("LISTBOX"), std::string_view("LOADONCALL"), std::string_view("LTEXT"), std::string_view("MENU"), std::string_view("MENUBARBREAK"),
    std::string_view("MENUBREAK"), std::string_view("MENUITEM"), std::string_view("MOVEABLE"), std::string_view("NOINVERT"), std::string_view("NONSHARED"),
    std::string_view("NOT"), std::string_view("OWNERDRAW"), std::string_view("POPUP"), std::string_view("PRELOAD"), std::string_view("PRODUCTVERSION"),
    std::string_view("PURE"), std::string_view("PUSHBUTTON"), std::string_view("RADIOBUTTON"), std::string_view("RCDATA"), std::string_view("RTEXT"),
    std::string_view("SCROLLBAR"), std::string_view("SEPARATOR"), std::string_view("SHARED"), std::string_view("SHIFT"), std::string_view("STATIC"),
    std::string_view("STYLE"), std::string_view("VALUE"), std::string_view("VIRTKEY")};
constexpr std::array kWordsOf32Bits{
    std::string_view("AUTO3STATE"), std::string_view("AUTOCHECKBOX"), std::string_view("AUTORADIOBUTTON"), std::string_view("CHARACTERISTICS"), std::string_view("EXSTYLE"),
    std::string_view("LANGUAGE"), std::string_view("PUSHBOX"), std::string_view("STATE3"), std::string_view("USERBUTTON"), std::string_view("VERSION")};

bool is_known(std::string_view word, bool is_32) {
    const auto is_it = [&](std::string_view w) { return text::iequals(w, word); };
    return std::ranges::any_of(kWords, is_it) || (is_32 && std::ranges::any_of(kWordsOf32Bits, is_it));
}

// Windows' code page 1252, 80h to 9Fh; the others are the same in Unicode. (What it leaves out stays as it is.)
constexpr std::array<char16_t, 32> kPage1252{0x20AC, 0x81, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x8D, 0x017D, 0x8F,
                                             0x90, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x9D, 0x017E, 0x0178};

std::u16string characters_of_utf8(std::string_view s) {
    std::u16string out;
    for (std::size_t i = 0; i < s.size();) {
        const auto lead = static_cast<unsigned char>(s[i++]);
        const std::size_t more = lead >= 0xF0 ? 3 : lead >= 0xE0 ? 2 : lead >= 0xC0 ? 1 : 0;
        char32_t c = more == 0 ? lead : lead & (0x3Fu >> more);
        for (std::size_t k = 0; k < more && i < s.size(); ++k) c = c << 6 | (static_cast<unsigned char>(s[i++]) & 0x3Fu);
        if (c >= 0x10000) {
            out += static_cast<char16_t>(0xD800 + ((c - 0x10000) >> 10));
            c = 0xDC00 + ((c - 0x10000) & 0x3FF);
        }
        out += static_cast<char16_t>(c);
    }
    return out;
}

}  // namespace

std::u16string Text::characters(int code_page) const {
    if (is_wide) return wide;
    if (code_page == 65001) return characters_of_utf8(narrow);
    if (code_page == 28591) return {reinterpret_cast<const std::uint8_t*>(narrow.data()), reinterpret_cast<const std::uint8_t*>(narrow.data()) + narrow.size()};
    std::u16string out;
    for (const char c : narrow) {
        const auto b = static_cast<unsigned char>(c);
        out += b >= 0x80 && b < 0xA0 ? kPage1252[b - 0x80] : static_cast<char16_t>(b);
    }
    return out;
}

Reader::Reader(std::string script, std::string file, const Options& options) : script_(std::move(script)), file_(std::move(file)), options_(options) {}

// ---- blanks, comments and lines ---------------------------------------------------------------------------------------------

void Reader::skip_blanks() {
    for (;;) {
        const char c = look();
        if (at_ >= script_.size()) return;
        if (c == '\n') {
            ++line_;
            ++at_;
            at_line_start_ = true;
        } else if (is_blank(c)) {
            ++at_;
        } else if (c == '#' && at_line_start_) {
            directive();
        } else if (c == ';' || (c == '/' && look(1) == '/')) {
            at_ = std::min(script_.find('\n', at_), script_.size());
        } else if (c == '/' && look(1) == '*') {
            const std::size_t end = std::min(script_.find("*/", at_ + 2), script_.size() - 2) + 2;
            for (; at_ < end; ++at_) line_ += script_[at_] == '\n' ? 1 : 0;
        } else {
            return;
        }
    }
}

// What the preprocessor leaves: #line and #pragma.
void Reader::directive() {
    const std::size_t end = std::min(script_.find('\n', at_), script_.size());
    std::string_view line = std::string_view(script_).substr(at_, end - at_);
    at_ = std::min(end + 1, script_.size());
    if (!line.starts_with("#line ")) {
        if (!options_.is_32) stop(Say::InvalidDirective);
        ++line_;
        return;
    }
    line.remove_prefix(6);
    const std::size_t blank = std::min(line.find(' '), line.size());
    line_ = text::parse_int<std::size_t>(line.substr(0, blank), 10).value_or(line_);
    const std::size_t from = line.find('"'), to = line.rfind('"');
    if (from == std::string_view::npos || to <= from) return;
    file_.clear();
    for (std::size_t i = from + 1; i < to; ++i) {
        if (line[i] == '\\' && i + 1 < to) ++i;
        file_ += line[i];
    }
}

// ---- raw words --------------------------------------------------------------------------------------------------------------

bool Reader::at_end() {
    put_back();
    skip_blanks();
    return at_ >= script_.size();
}

std::string Reader::look_raw_word() {
    if (at_end()) return {};
    if (look() == hidden::kQuote) stop(Say::TextWithoutEnd);
    std::size_t end = at_;
    while (end < script_.size() && !is_blank(script_[end])) ++end;
    return script_.substr(at_, end - at_);
}

std::string Reader::raw_word() {
    std::string word = look_raw_word();
    at_ += word.size();
    if (!word.empty()) {
        at_line_start_ = false;
        last_word_ = word;
    }
    return word;
}

bool Reader::skip_raw_word(std::string_view word) { return text::iequals(look_raw_word(), word) && (raw_word(), true); }

// A number begins with a digit. In 16 bits it is as long as there are digits; in 32 bits every character counts as one, which makes 1+1 the
// number 51, and 0x20 is one, too. Nought and what 16 bits do not hold are names.
Name Reader::name_of(std::string word) const {
    if (word.empty() || !is_digit(word[0])) return word;
    std::uint32_t n = 0;
    if (options_.is_32 && word.size() > 2 && word[0] == '0' && (word[1] == 'x' || word[1] == 'X')) {
        for (std::size_t i = 2; i < word.size() && hex_value(word[i]) >= 0; ++i) n = n * 16 + static_cast<std::uint32_t>(hex_value(word[i]));
    } else {
        for (const char c : word) {
            if (!options_.is_32 && !is_digit(c)) break;
            n = n * 10 + static_cast<std::uint32_t>(c - '0');
        }
    }
    if (n == 0 || n > 0xFFFF) return word;
    return static_cast<std::uint16_t>(n);
}

Name Reader::name_as_written() {
    if (options_.is_of_module) {
        if (!at_end() && look() == '"') return text_here(false).narrow;
        if (is_digit(look())) return static_cast<std::uint16_t>(number_here().value);
    }
    return name_of(raw_word());
}

Name Reader::name() {
    Name n = name_as_written();
    if (auto* word = std::get_if<std::string>(&n); word != nullptr && !options_.is_of_module) *word = text::upper(*word);
    return n;
}

std::string Reader::file_name() {
    if (!at_end() && look() == '"') return text_here(false).narrow;
    std::string name = look_raw_word();
    name.resize(std::min(name.size(), name.find(',')));
    at_ += name.size();
    if (!name.empty()) last_word_ = name;
    return name;
}

bool Reader::at_data() {
    if (at_end()) return false;
    if (look() == '{') return true;
    return text::iequals(look_raw_word(), "BEGIN");
}

// ---- tokens -----------------------------------------------------------------------------------------------------------------

void Reader::put_back() {
    if (!next_) return;
    next_.reset();
    at_ = before_next_.at;
    line_ = before_next_.line;
    file_ = std::move(before_next_.file);
    at_line_start_ = before_next_.at_line_start;
}

const Reader::Token& Reader::peek() {
    if (!next_) {
        before_next_ = {at_, line_, file_, at_line_start_};
        next_ = next();
    }
    return *next_;
}

Reader::Token Reader::take() {
    peek();
    return std::move(*std::exchange(next_, std::nullopt));
}

Reader::Token Reader::next() {
    skip_blanks();
    at_line_start_ = false;
    Token t;
    if (at_ >= script_.size()) return t;
    const char c = look();
    if (c == hidden::kQuote) stop(Say::TextWithoutEnd);
    if (c == '"' || (c == 'L' && look(1) == '"' && options_.is_32)) {
        t.kind = Token::Kind::Text;
        if (c == 'L') ++at_;
        t.text = text_here(c == 'L');
        return t;
    }
    if (is_digit(c)) {
        t.kind = Token::Kind::Number;
        t.number = number_here();
        return t;
    }
    constexpr std::string_view kMarks = "{}(),+-|&~";
    if (kMarks.find(c) != std::string_view::npos) {
        t.kind = Token::Kind::Mark;
        t.spelling.assign(1, c);
        ++at_;
        return t;
    }
    const std::size_t from = at_;
    while (at_ < script_.size() && !is_blank(look()) && kMarks.find(look()) == std::string_view::npos && look() != '"' && look() != ';') ++at_;
    t.kind = Token::Kind::Word;
    t.spelling = script_.substr(from, at_ - from);
    if (c == '\'' && t.spelling.size() > 1 && t.spelling.back() == '\'') t.spelling.pop_back();     // (it is named without its end)
    t.is_unknown = !is_known(t.spelling, options_.is_32);
    return t;
}

// Decimal (08, too) or 0x: with what follows it up to the next blank or mark, an L in which makes it long.
Number Reader::number_here() {
    Number n;
    if (look() == '0' && (look(1) == 'x' || look(1) == 'X')) {
        for (at_ += 2; hex_value(look()) >= 0; ++at_) n.value = n.value * 16 + static_cast<std::uint32_t>(hex_value(look()));
    } else {
        for (; is_digit(look()); ++at_) n.value = n.value * 10 + static_cast<std::uint32_t>(look() - '0');
    }
    constexpr std::string_view kEnds = "{}(),+-|&~;\"";
    for (; at_ < script_.size() && !is_blank(look()) && kEnds.find(look()) == std::string_view::npos; ++at_) n.is_long |= look() == 'L' || look() == 'l';
    return n;
}

// What stands between the quotes, "" made one.
std::string Reader::raw_text_here() {
    std::string raw;
    for (++at_;; ++at_) {
        if (at_ >= script_.size()) stop(Say::TextWithoutEnd);
        const char c = script_[at_];
        if (c == '"') {
            if (look(1) != '"') break;
            ++at_;
        } else if (c == '\n') {
            ++line_;
        }
        raw += c == hidden::kQuote ? '"' : c == hidden::kBackslash ? '\\' : c == hidden::kLineEnd ? '\n' : c == hidden::kQuestion ? '?' : c;
    }
    ++at_;
    return raw;
}

Text Reader::text_here(bool is_wide) {
    const std::string raw = raw_text_here();
    Text out;
    out.is_wide = is_wide;
    const auto put = [&](std::uint32_t c) {
        if (is_wide) out.wide += static_cast<char16_t>(c);
        else out.narrow += static_cast<char>(c);
    };
    std::size_t i = 0;
    const auto skip_line = [&] {        // (the next one begins at what is not blank)
        while (i < raw.size() && is_blank(raw[i])) ++i;
    };
    while (i < raw.size()) {
        const char c = raw[i++];
        if (c == '\n') {
            put(' ');
            put('\n');
            skip_line();
            continue;
        }
        if (c != '\\') {
            put(is_wide ? Text{std::string(1, c), {}, false}.characters(options_.code_page)[0] : static_cast<unsigned char>(c));
            continue;
        }
        if (i >= raw.size()) break;     // (Microsoft's goes on here into what its buffer held before)
        const char e = raw[i++];
        if (is_octal(e)) {
            std::uint32_t n = static_cast<std::uint32_t>(e - '0');
            for (int k = 0; k < 2 && i < raw.size() && is_octal(raw[i]); ++k) n = n * 8 + static_cast<std::uint32_t>(raw[i++] - '0');
            put(n);
        } else if (e == 'x' || e == 'X') {
            std::uint32_t n = 0;
            for (int k = 0; k < (is_wide ? 4 : 2) && i < raw.size() && hex_value(raw[i]) >= 0; ++k) n = n * 16 + static_cast<std::uint32_t>(hex_value(raw[i++]));
            put(n);
        } else if (e == 'n') {
            put('\n');
        } else if (e == 'r') {
            put('\r');
        } else if (e == 't') {
            put('\t');
        } else if (e == 'a') {
            put('\b');
        } else if (e == '\\' || e == '"') {
            put(static_cast<unsigned char>(e));
        } else if (e == '\n') {
            if (!options_.is_32) put('\n');
            skip_line();
        }                               // (another letter goes with its \)
    }
    constexpr std::size_t kLongest = 255;
    if (!options_.is_32 && out.size() > kLongest) stop(Say::TextTooLong);
    return out;
}

bool Reader::at_word(std::string_view word) { return peek().kind == Token::Kind::Word && text::iequals(peek().spelling, word); }
bool Reader::skip_word(std::string_view word) { return at_word(word) && (take(), true); }
std::string Reader::look_word() { return peek().kind == Token::Kind::Word ? text::upper(peek().spelling) : std::string(); }
bool Reader::at_mark(char mark) { return peek().kind == Token::Kind::Mark && peek().spelling[0] == mark; }
bool Reader::skip_mark(char mark) { return at_mark(mark) && (take(), true); }
bool Reader::at_text() { return peek().kind == Token::Kind::Text; }
bool Reader::at_number() { return peek().kind == Token::Kind::Number || at_mark('-') || at_mark('~') || at_mark('('); }
bool Reader::skip_begin() { return skip_mark('{') || skip_word("BEGIN"); }
bool Reader::at_block_end() { return at_mark('}') || at_word("END"); }
bool Reader::skip_block_end() { return at_block_end() && (take(), true); }
Text Reader::text() { return take().text; }

Say Reader::fault_here(Say what) {
    if (!peek().is_unknown) return what;
    switch (what) {
    case Say::BeginInStrings: case Say::BeginInKeys: case Say::BeginInMenu: case Say::BeginInVersion: case Say::VersionField: case Say::DialogNumber:
        return what;
    default: return Say::UndefinedWord;
    }
}

std::string Reader::shown() {
    if (!next_) return {};
    if (next_->kind == Token::Kind::Number) return std::to_string(next_->number.value);
    return next_->kind == Token::Kind::Text ? next_->text.narrow : next_->spelling;
}

// ---- numbers ----------------------------------------------------------------------------------------------------------------

Number Reader::primary() {
    if (skip_mark('-')) {                           // (one with a blank behind it is a nought of its own)
        if (!is_digit(look())) return {};
        const Number n = primary();
        return {0u - n.value, n.is_long};
    }
    if (skip_mark('~')) {
        const Number n = primary();
        return {~n.value, n.is_long};
    }
    if (skip_mark('(')) {
        const Number n = expression();
        if (!skip_mark(')')) stop(Say::MismatchedParentheses);
        return n;
    }
    if (peek().kind != Token::Kind::Number) stop_here(Say::NumberExpected);
    return take().number;
}

Number Reader::expression() {
    Number n = primary();
    for (;;) {
        const char mark = peek().kind == Token::Kind::Mark ? next_->spelling[0] : '\0';
        if (mark != '+' && mark != '-' && mark != '|' && mark != '&') return n;
        take();
        const Number right = primary();
        n.value = mark == '+' ? n.value + right.value : mark == '-' ? n.value - right.value : mark == '|' ? n.value | right.value : n.value & right.value;
        n.is_long |= right.is_long;
    }
}

std::uint32_t Reader::style(std::uint32_t from, Say fault) {
    bool is_first = true;
    char mark = '|';
    do {
        const bool is_away = skip_word("NOT");
        if (!at_number()) stop_here(fault);
        const std::uint32_t n = primary().value;
        if (is_away) from &= ~n;
        else if (is_first || mark == '|') from |= n;
        else if (mark == '+') from += n;
        else if (mark == '-') from -= n;
        else from &= n;
        is_first = false;
        mark = '\0';
        for (const char m : options_.is_32 ? std::string_view("|+-&") : std::string_view("|"))
            if (mark == '\0' && skip_mark(m)) mark = m;
    } while (mark != '\0');
    return from;
}

}  // namespace cb::build::rc
