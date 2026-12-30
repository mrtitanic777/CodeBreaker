#include "build/rc/script_text.hpp"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <optional>

#include "core/text.hpp"

namespace cb::build::rc {
namespace {

bool is_blank(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\f' || c == '\v'; }
bool is_letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
bool is_digit(char c) { return c >= '0' && c <= '9'; }

class Rewriter {
public:
    Rewriter(std::string_view text, bool is_header) : text_(text), is_header_(is_header) {}

    std::string run() {
        while (at_ < text_.size()) line();
        return std::move(out_);
    }

private:
    char look(std::size_t ahead = 0) const { return at_ + ahead < text_.size() ? text_[at_ + ahead] : '\0'; }
    bool at_line_end() const { return at_ >= text_.size() || text_[at_] == '\n'; }
    void copy(std::size_t count) { put(text_.substr(at_, count)), at_ += count; }
    void put(std::string_view s) {
        if (!is_dropped_) out_ += s;
    }
    std::string_view word_here() const {
        std::size_t n = 0;
        while (is_letter(look(n))) ++n;
        return text_.substr(at_, n);
    }

    void line();
    void blanks_and_comments();
    void comment();
    void code(bool is_directive);
    void text(bool is_directive);
    void later_line(std::size_t end);
    std::string_view call(std::size_t end, std::size_t length) const;
    void character();
    void put(char c) { put(std::string_view(&c, 1)); }
    std::optional<std::size_t> end_of_text(std::size_t from) const;
    void end_line();

    std::string_view text_;
    std::string out_;
    std::size_t at_ = 0, line_start_ = 0;
    std::size_t owed_ = 0;          // line ends that were taken into a text
    bool is_header_;
    bool is_dropped_ = false;
    bool is_directive_ = false;     // the line is one
};

void Rewriter::end_line() {
    is_dropped_ = is_directive_ = false;
    if (at_ < text_.size()) ++at_;
    out_.append(owed_ + 1, '\n');
    owed_ = 0;
    line_start_ = at_;
}

// A comment of C, whole; its line ends stay, those in a directive behind it.
void Rewriter::comment() {
    const std::size_t end = std::min(text_.find("*/", at_ + 2), text_.size());
    const std::string_view all = text_.substr(at_, std::min(end + 2, text_.size()) - at_);
    if (end == text_.size()) {
        out_ += all;                // (the preprocessor says so)
    } else {
        out_ += ' ';
        const auto ends = static_cast<std::size_t>(std::ranges::count(all, '\n'));
        if (is_directive_) owed_ += ends;
        else out_.append(ends, '\n');
        if (const std::size_t last = all.rfind('\n'); last != std::string_view::npos) line_start_ = at_ + last + 1;
    }
    at_ += all.size();
}

void Rewriter::blanks_and_comments() {
    for (;;) {
        if (is_blank(look())) copy(1);
        else if (look() == '/' && look(1) == '*') comment();
        else return;
    }
}

void Rewriter::line() {
    blanks_and_comments();
    if (look() == '#') {
        is_directive_ = true;
        std::size_t n = 1;
        while (is_blank(look(n))) ++n;
        copy(n);
        const std::string_view name = word_here();
        // (names of files and what is only shown stay as they are)
        if (name == "include" || name == "line" || name == "error" || name == "pragma") {
            while (!at_line_end()) copy(look() == '\\' && look(1) == '\n' ? 2 : 1);
        } else {
            code(true);
        }
        return end_line();
    }
    if (is_header_) {
        is_dropped_ = true;
    } else if (const std::string_view word = word_here(); text::iequals(word, "rcinclude") && is_blank(look(word.size()))) {
        at_ += word.size();
        while (is_blank(look())) ++at_;
        const std::size_t start = at_;
        while (!at_line_end()) ++at_;
        std::string_view name = text_.substr(start, at_ - start);
        while (!name.empty() && is_blank(name.back())) name.remove_suffix(1);
        put("#include \"");
        put(name);
        put("\"");
        return end_line();
    }
    code(false);
    end_line();
}

// The rest of a line.
void Rewriter::code(bool is_directive) {
    while (!at_line_end()) {
        const char c = look();
        if (c == '/' && look(1) == '*') {
            comment();
        } else if ((c == '/' && look(1) == '/') || (c == ';' && !is_directive && !is_header_)) {
            const bool goes_on = c == '/';          // (behind a \\ at the end of the line)
            while (!at_line_end()) {
                if (goes_on && look() == '\\' && (look(1) == '\n' || (look(1) == '\r' && look(2) == '\n'))) {
                    at_ += look(1) == '\n' ? 2 : 3;
                    line_start_ = at_;
                    ++owed_;
                } else {
                    ++at_;
                }
            }
        } else if (c == '\\' && (look(1) == '\n' || (look(1) == '\r' && look(2) == '\n'))) {
            const std::size_t count = look(1) == '\n' ? 2 : 3;
            if (is_dropped_) ++owed_;
            copy(count);
            line_start_ = at_;
        } else if (c == '"') {
            text(is_directive);
        } else if (c == '\'' && is_header_) {       // (a character of C, which may be a quote)
            std::size_t n = 1;
            for (; at_ + n < text_.size() && look(n) != '\'' && look(n) != '\n'; ++n)
                if (look(n) == '\\' && look(n + 1) != '\n') ++n;
            copy(look(n) == '\'' ? n + 1 : 1);
        } else {
            copy(1);
        }
    }
}

// Where the text that begins at `from` ends: at a quote that is not the first of two. A script's text may go over lines; one that would swallow a
// directive has no end.
std::optional<std::size_t> Rewriter::end_of_text(std::size_t from) const {
    for (std::size_t i = from + 1; i < text_.size(); ++i) {
        if (text_[i] == '"') {
            if (i + 1 >= text_.size() || text_[i + 1] != '"') return i;
            ++i;
        } else if (text_[i] == '\n') {
            std::size_t next = i + 1;
            while (next < text_.size() && is_blank(text_[next])) ++next;
            if (next < text_.size() && text_[next] == '#') return std::nullopt;
        }
    }
    return std::nullopt;
}

void Rewriter::text(bool is_directive) {
    if (is_header_ && !is_directive) {              // (as C has it: only to find its end)
        std::size_t n = 1;
        for (; at_ + n < text_.size() && look(n) != '"' && look(n) != '\n'; ++n)
            if (look(n) == '\\' && look(n + 1) != '\n') ++n;
        copy(look(n) == '"' ? n + 1 : n);
        return;
    }
    if (is_directive) {                             // (a macro with \" is one of C's: it stays as it is)
        std::size_t n = 1;
        bool has_quote = false;
        for (; at_ + n < text_.size() && look(n) != '"' && look(n) != '\n'; ++n)
            if (look(n) == '\\' && look(n + 1) != '\n') has_quote |= look(++n) == '"';
        if (has_quote) return copy(look(n) == '"' ? n + 1 : n);
    }
    const std::optional<std::size_t> end = end_of_text(at_);
    if (is_directive && (!end || text_.substr(at_, *end - at_).find('\n') != std::string_view::npos)) return copy(1);
    if (!end) {                                     // (the reader says so when it comes to it)
        put(" ");
        put(std::string_view(&hidden::kQuote, 1));
        ++at_;
        return;
    }
    put('"');
    ++at_;
    while (at_ < *end && look() != '\n') character();
    while (at_ < *end) {
        character();
        later_line(*end);
    }
    copy(1);
}

// One character inside a text.
void Rewriter::character() {
    const char c = text_[at_];
    if (c == '"') {
        put(hidden::kQuote);
        ++at_;
    } else if (c == '\\') {
        put(hidden::kBackslash);
    } else if (c == '?') {
        put(hidden::kQuestion);
    } else if (c == '\n') {
        put(hidden::kLineEnd);
        ++owed_;
        line_start_ = at_ + 1;
    } else if (c == '\t') {                         // (blanks up to the next column that 8 divides)
        constexpr std::size_t kTab = 8;
        std::size_t column = 0;
        for (std::size_t i = line_start_; i < at_; ++i) column = text_[i] == '\t' ? (column / kTab + 1) * kTab : column + 1;
        put(std::string(kTab - column % kTab, ' '));
    } else if (c != '\r') {
        put(c);
    }
    ++at_;
}

// The second or a later line of a text, whose end is at `end`: Microsoft's preprocessor takes it for code. Comments go, words may be macros, and
// what stands between two ' (or behind a single one) stays.
void Rewriter::later_line(std::size_t end) {
    const auto is_in_line = [&] { return at_ < end && look() != '\n'; };
    while (is_in_line()) {
        if (look() == '\'') {
            character();
            while (is_in_line() && look() != '\'') character();
            if (is_in_line()) character();
        } else if (look() == '/' && look(1) == '/') {
            while (is_in_line()) ++at_;
        } else if (const std::size_t close = look() == '/' && look(1) == '*' ? text_.find("*/", at_ + 2) : std::string_view::npos; close < end) {
            for (; at_ < close + 2; ++at_)
                if (look() == '\n') put(hidden::kLineEnd), ++owed_, line_start_ = at_ + 1;
        } else if (look() == '\\') {                // (the letter behind it is no word's)
            character();
            if (is_in_line()) character();
        } else if (is_letter(look())) {
            std::size_t n = 1;
            while (is_letter(look(n)) || is_digit(look(n))) ++n;
            const std::string_view with_arguments = call(end, n);
            const std::string_view word = with_arguments.empty() ? text_.substr(at_, n) : with_arguments;
            put(hidden::kWord);
            put("\" ");
            put(word);
            put(" \"");
            put(hidden::kAsItWas);
            put(word);
            put(hidden::kWord);
            at_ += word.size();
        } else {
            character();
        }
    }
}

// The word of `length` characters here with the arguments behind it, if it has some that end in the same line and are nothing but words,
// numbers and signs.
std::string_view Rewriter::call(std::size_t end, std::size_t length) const {
    std::size_t i = at_ + length, depth = 0;
    while (i < end && text_[i] == ' ') ++i;
    if (i >= end || text_[i] != '(') return {};
    for (; i < end; ++i) {
        const char c = text_[i];
        if (c == '(') ++depth;
        else if (c == ')' && --depth == 0) return text_.substr(at_, i + 1 - at_);
        else if (!is_letter(c) && !is_digit(c) && std::string_view(" ),.+-*<>=").find(c) == std::string_view::npos) return {};
    }
    return {};
}

}  // namespace

std::string script_for_c(std::string_view text) { return Rewriter(text, false).run(); }
std::string texts_joined(std::string_view text) {
    const auto without_blanks = [](std::string_view s) {
        std::string out;
        std::ranges::copy_if(s, std::back_inserter(out), [](char c) { return !is_blank(c) && c != '\n'; });
        return out;
    };
    std::string out;
    // (a word stands so: kWord " what became of it " kAsItWas the word kWord)
    for (std::size_t from; (from = text.find(hidden::kWord)) != std::string_view::npos;) {
        const std::size_t old = text.find(hidden::kAsItWas, from), to = text.find(hidden::kWord, from + 1);
        if (old == std::string_view::npos || to == std::string_view::npos) break;
        out += text.substr(0, from);
        const std::string_view became = text::trim(text.substr(from + 2, old - 1 - (from + 2))), was = text.substr(old + 1, to - old - 1);
        out += without_blanks(became) == without_blanks(was) ? was : became;
        text.remove_prefix(to + 1);
    }
    return out += text;
}
std::string header_for_c(std::string_view text) { return Rewriter(text, true).run(); }

bool is_header(std::string_view path) {
    const std::size_t dot = path.find_last_of("./\\:");
    if (dot == std::string_view::npos || path[dot] != '.') return false;
    const std::string_view ending = path.substr(dot + 1);
    return text::iequals(ending, "h") || text::iequals(ending, "c");
}

}  // namespace cb::build::rc
