// The text of one file, cut into tokens. Lines that end with a backslash are joined, trigraphs replaced and comments left out here.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "build/front/token.hpp"
#include "build/front/unit.hpp"

namespace cb::build::front {

class Source {
public:
    Source(Unit& unit, std::string_view text, std::uint32_t file);

    // The next token, LineEnd at each line's end, End for ever at the last.
    Token next();
    // `<name>` behind #include: the next token, when that is what stands there.
    Token next_header();
    // What is left of the line, as it is written (for #error and #pragma message).
    std::string rest_of_line();
    // On to the end of a line that #if leaves out: a comment that begins in it may end lines later.
    void leave_line();
    void skip_to_line_end();
    // In a group that #if leaves out nothing is said about quotes that do not end.
    void set_skipping(bool on) { skipping_ = on; }

    std::uint32_t file() const { return file_; }
    // #line: the next line has this number, and the file this name.
    void rename(std::uint32_t next_line, std::uint32_t file);

private:
    char peek(std::size_t ahead = 0) const { return at_ + ahead < text_.size() ? text_[at_ + ahead] : '\0'; }
    void go(std::size_t count);
    bool skip_space();              // true: there was some
    Token quoted(Token t, std::size_t start);
    Token made(Token t, std::size_t start);
    Mark mark();
    void assembly_brace(const Token& t);

    Unit& unit_;
    std::string text_;                                          // joined lines, without trigraphs
    std::vector<std::pair<std::size_t, std::uint32_t>> joins_;  // where a line was joined, and how many lines are missing by then
    std::size_t next_join_ = 0;
    std::size_t at_ = 0, line_start_ = 0;
    std::uint32_t line_ = 1;
    std::uint32_t file_;
    bool starts_line_ = true;
    bool skipping_ = false;
    // Inside _asm a semicolon starts a comment.
    enum class Assembly : std::uint8_t { No, Begins, Line, Block } assembly_ = Assembly::No;
    int braces_ = 0;
    // A directive has nothing to do with the _asm it stands in.
    bool in_directive_ = false;
    Assembly around_ = Assembly::No;
    int braces_around_ = 0;
};

// A mark and how it is written.
std::string_view text_of(Mark mark);

// Whether two texts put together (##) are one token, and which.
Token single_token(Unit& unit, std::string_view text, Position at);

}  // namespace cb::build::front
