// The words of a line of assembler source, and what a name or a number may look like.
#pragma once

#include <cstddef>
#include <algorithm>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace cb::build::own_masm {

// What is wrong with a statement: MASM's number, and what it is about.
struct Fault {
    int number;
    std::string about;
};

struct Word {
    enum class Kind : std::uint8_t { End, Name, Number, Real, Text, Mark };
    Kind kind = Kind::End;
    std::string text;           // Text: without its quotes; Name: as it was written
    std::string small;          // Name: in small letters
    std::size_t at = 0;         // where it stands in the line
    std::size_t end = 0;
};

// (std::ranges::contains is C++23's)
template <class Range, class T>
bool is_among(const Range& all, const T& one) {
    return std::ranges::find(all, one) != std::ranges::end(all);
}

bool starts_name(char c);
bool is_in_name(char c);
bool is_blank(char c);
char small_letter(char c);
std::string in_small(std::string_view s);
std::string in_capitals(std::string_view s);
bool same_name(std::string_view a, std::string_view b);        // whatever the case
std::string_view trimmed(std::string_view s);

// Where a quoted text that starts at `at` ends (behind its last quote; the line's end when it has none).
std::size_t end_of_quoted(std::string_view line, std::size_t at);
// Where `<...>`, that starts at `at`, ends; `!` takes the next character as it is.
std::size_t end_of_literal(std::string_view line, std::size_t at);
// The line without its comment.
std::string_view without_comment(std::string_view line);
// What `<...>` says, `!` taken away.
std::string text_of_literal(std::string_view inside);

// A line's words, the last of them the end. A point belongs to the name behind it at the start of a statement (`.if`).
std::vector<Word> words_of(std::string_view line);

// A whole number as it is written, its base from its last letter or else `radix`.
std::optional<std::int64_t> number_of(std::string_view text, int radix);
std::string in_radix(std::int64_t number, int radix);

}  // namespace cb::build::own_masm
