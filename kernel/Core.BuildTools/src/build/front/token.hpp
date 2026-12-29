// The tokens of a source: first as the preprocessor sees them, then as C and C++ do.
#pragma once

#include <cstdint>
#include <vector>

#include "build/front/arena.hpp"
#include "build/front/diagnostics.hpp"

namespace cb::build::front {

enum class TokenKind : std::uint8_t {
    End,            // of the source
    Name,
    Number,         // as it is written: 0x10L, 1.5e3
    Character,      // 'a', with its quotes and its L
    Text,           // "abc", the same
    Mark,           // ( + ->
    Pragma,         // a whole #pragma line: `value` is its number in TokenList::pragmas
    Header,         // <stdio.h>, behind #include only
    Comment,        // two slashes put together by ##: the rest of the line is one
    Other,          // a character C has no use for
    LineEnd,        // only within the preprocessor
};

enum class Mark : std::uint8_t {
    None,
    LeftParenthesis, RightParenthesis, LeftBracket, RightBracket, LeftBrace, RightBrace,
    Semicolon, Comma, Colon, Question, Dot, Arrow, Ellipsis,
    Plus, Minus, Star, Slash, Percent, Ampersand, Pipe, Caret, Tilde, Not,
    ShiftLeft, ShiftRight, Less, Greater, LessEqual, GreaterEqual, Equal, NotEqual, AndAnd, OrOr,
    Assign, PlusAssign, MinusAssign, StarAssign, SlashAssign, PercentAssign, AmpersandAssign, PipeAssign, CaretAssign, ShiftLeftAssign, ShiftRightAssign,
    Increment, Decrement,
    Scope, DotStar, ArrowStar,      // C++
    Based,                          // :>
    Hash, HashHash, HashAt,         // # ## #@
};

struct Token {
    TokenKind kind = TokenKind::End;
    Mark mark = Mark::None;
    bool space_before = false;
    bool starts_line = false;       // the first of its line (an _asm's instructions end with theirs)
    bool stays = false;             // a macro's name that is not replaced any more
    std::uint32_t value = 0;        // Pragma
    Position at;
    Name text = nullptr;            // as it is written

    bool is(Mark m) const { return kind == TokenKind::Mark && mark == m; }
    bool is_end() const { return kind == TokenKind::End; }
};

struct Pragma {
    Position at;
    std::vector<Token> tokens;      // behind `#pragma`, macros replaced where Microsoft C does
};

// A whole source, preprocessed.
struct TokenList {
    std::vector<Token> tokens;      // the last is End
    std::vector<Pragma> pragmas;
};

}  // namespace cb::build::front
