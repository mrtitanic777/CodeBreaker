// toolchain/asm/asm_expr.hpp -- the one numeric-expression evaluator the small-CPU assemblers read their operands with.
//
//     asm_expr::eval("label+2", labels, asm_expr::kZ80Syntax, pc)
//
// Every assembler under decompile/ (z80 and the lanes that reuse it, m68k, arm, mips, ppc, a64, cp1610, and the Odyssey 2 / Channel F
// pair) reads the same kind of thing -- numbers, labels, a symbol for "here", arithmetic -- but each accepts its own dialect and refuses
// what its own assembler refuses. A `Syntax` says which dialect: the number forms, the symbol for the current address, the operators and
// how they behave, the byte-extracting prefixes, and which texts the errors have. One `Syntax` per CPU is below; an expression one CPU
// rejected is still rejected by the same one. docs of the per-CPU differences: work/asm-expr-29/syntax.md.
//
// `lenient` (an assembler's first pass needs only sizes): a name that is not in `labels` is 0. Only the Syntaxes whose assembler had a
// lenient mode (a64, cp1610, Odyssey/Channel F) read it; for the others it is ignored.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "core/error.hpp"
#include "toolchain/asm/labels.hpp"

namespace cb::decompile::asm_expr {

// A label that is not in the table: routine in a two-pass assembler, so it has its own type and the name.
class UnknownLabel : public ParseError {
public:
    explicit UnknownLabel(std::string name) : ParseError("", 0, 0, "unknown label " + name), name_(std::move(name)) {}
    const std::string& name() const { return name_; }
    CB_ERROR_BOILERPLATE(UnknownLabel)

private:
    std::string name_;
};

struct Syntax {
    // How the expression is read.
    //   Tokenized  whole expression is split into tokens first (an unknown label is reported before a syntax error), then parsed by
    //              precedence; `<x` / `>x` take the low / high byte of everything that follows.
    //   Scanned    parsed by precedence straight from the characters; the first problem met is the one reported.
    //   Flat       a run of terms joined by + and - with no precedence (`a - -b`, a trailing sign is allowed); `<` / `>` before a term
    //              take that term's low / high byte.
    enum class Grammar { Tokenized, Scanned, Flat };
    // What + - * / << >> do with a result that does not fit.
    //   Checked   (the Tokenized grammar's) an overflow of 64 bits, a negative shift count, and a division by zero are refused; `/` rounds
    //             toward minus infinity.
    //   Wrapping  `/` truncates and a division by zero is refused; a shift count outside 0..62 is refused; the rest wraps.
    //   Masked    the shift count is taken modulo 64; the rest wraps.
    enum class Arithmetic { Checked, Wrapping, Masked };
    // The wording of the errors (they differ from assembler to assembler and tests check them).
    enum class Errors { Z80, Gnu, A64, Flat };

    Grammar grammar = Grammar::Tokenized;
    Arithmetic arithmetic = Arithmetic::Checked;
    Errors errors = Errors::Z80;

    // Numbers. Decimal is always read.
    bool dollar_hex = false;        // $1F
    bool hex_0x = false;            // 0x1F
    bool hex_h_suffix = false;      // 1Fh
    bool percent_binary = false;    // %0101
    bool binary_0b = false;         // 0b0101
    bool char_literals = false;     // 'c' (a UTF-8 character is read whole)
    bool bare_dollar_is_name = false;   // Flat only: a `$` alone is looked up as a name (else it is a number with no digits)
    bool digits_wrap = false;       // Scanned only: a number too big for 64 bits wraps, and a digit outside the base ends the number

    // The current address. `here` is the character that stands for it ('$' for the Z80, '.' for ARM; 0: none); `star_alone_here`: an
    // expression that is just `*` is also "here" (m68k).
    char here = 0;
    bool star_alone_here = false;
    // Names: letters, '_' and the characters of `name_extra` start a name, digits may follow. `utf8_names`: the bytes of a multi-byte
    // character are letters. `here_blocker_extra`: with `here == '.'`, `.` is "here" only when the next character is not a letter,
    // a digit, '_' or one of these.
    std::string_view name_extra;
    bool utf8_names = false;
    std::string_view here_blocker_extra;

    // Operators (+ - * ~ ( ) & | << >> are read by every Syntax with a grammar other than Flat).
    bool has_xor = false;           // ^
    bool has_divide = false;        // /
    bool byte_prefix = false;       // < and > before an expression (Tokenized: the whole of it; Flat: one term)
    bool lo12 = false;              // :lo12: before a unary operand: its low 12 bits
    bool hi_lo_functions = false;   // %hi(x) and %lo(x)
    bool at_parts = false;          // x@ha  x@l  x@h
};

// The Syntax of each assembler. (Members in declaration order: grammar, arithmetic, errors, dollar_hex, hex_0x, hex_h_suffix,
// percent_binary, binary_0b, char_literals, bare_dollar_is_name, digits_wrap, here, star_alone_here, name_extra, utf8_names,
// here_blocker_extra, has_xor, has_divide, byte_prefix, lo12, hi_lo_functions, at_parts.)

// Z80, SM83, SH-2, TLCS-900 and every lane that reuses z80::value.
inline constexpr Syntax kZ80Syntax{.grammar = Syntax::Grammar::Tokenized, .arithmetic = Syntax::Arithmetic::Checked, .errors = Syntax::Errors::Z80,
                                   .dollar_hex = true, .hex_0x = true, .hex_h_suffix = true, .percent_binary = true, .char_literals = true,
                                   .here = '$', .name_extra = ".@", .utf8_names = true,
                                   .has_xor = true, .has_divide = true, .byte_prefix = true};
// The Z80's, with `*` alone for "here".
inline constexpr Syntax kM68kSyntax{.grammar = Syntax::Grammar::Tokenized, .arithmetic = Syntax::Arithmetic::Checked, .errors = Syntax::Errors::Z80,
                                    .dollar_hex = true, .hex_0x = true, .hex_h_suffix = true, .percent_binary = true, .char_literals = true,
                                    .here = '$', .star_alone_here = true, .name_extra = ".@", .utf8_names = true,
                                    .has_xor = true, .has_divide = true, .byte_prefix = true};
inline constexpr Syntax kArmSyntax{.grammar = Syntax::Grammar::Scanned, .arithmetic = Syntax::Arithmetic::Wrapping, .errors = Syntax::Errors::Gnu,
                                   .hex_0x = true, .binary_0b = true,
                                   .here = '.', .name_extra = ".$", .here_blocker_extra = ".$",
                                   .has_xor = true, .has_divide = true};
inline constexpr Syntax kMipsSyntax{.grammar = Syntax::Grammar::Scanned, .arithmetic = Syntax::Arithmetic::Wrapping, .errors = Syntax::Errors::Gnu,
                                    .hex_0x = true,
                                    .here = '.', .name_extra = ".@",
                                    .has_xor = true, .has_divide = true, .hi_lo_functions = true};
inline constexpr Syntax kPpcSyntax{.grammar = Syntax::Grammar::Scanned, .arithmetic = Syntax::Arithmetic::Wrapping, .errors = Syntax::Errors::Gnu,
                                   .hex_0x = true,
                                   .here = '.', .name_extra = ".$",
                                   .has_xor = true, .has_divide = true, .at_parts = true};
inline constexpr Syntax kA64Syntax{.grammar = Syntax::Grammar::Scanned, .arithmetic = Syntax::Arithmetic::Masked, .errors = Syntax::Errors::A64,
                                   .hex_0x = true, .binary_0b = true, .digits_wrap = true,
                                   .name_extra = ".$", .lo12 = true};
inline constexpr Syntax kCp1610Syntax{.grammar = Syntax::Grammar::Flat, .arithmetic = Syntax::Arithmetic::Wrapping, .errors = Syntax::Errors::Flat,
                                      .dollar_hex = true, .hex_0x = true,
                                      .name_extra = ".$"};
// Odyssey 2 (8048) and Channel F (F8).
inline constexpr Syntax kOdysseySyntax{.grammar = Syntax::Grammar::Flat, .arithmetic = Syntax::Arithmetic::Wrapping, .errors = Syntax::Errors::Flat,
                                       .dollar_hex = true, .hex_0x = true, .percent_binary = true, .bare_dollar_is_name = true,
                                       .name_extra = ".$%", .byte_prefix = true};

// The value of `expr`. `pc` is what "here" is. ParseError for anything that cannot be read, UnknownLabel (a ParseError) for a name not in
// `labels` where the Syntax's assembler reported that by type.
std::int64_t eval(std::string_view expr, const NameLabels& labels, const Syntax& syntax, std::uint32_t pc = 0, bool lenient = false);
// The same, reporting the error as a Result.
Result<std::int64_t> try_eval(std::string_view expr, const NameLabels& labels, const Syntax& syntax, std::uint32_t pc = 0, bool lenient = false);

// Split an operand list at the commas that are not inside parentheses; each piece is trimmed, an empty last piece is
// dropped.
std::vector<std::string> split_operands(std::string_view operands);
// Are the parentheses of the text balanced (never closing more than opened)?
bool balanced(std::string_view s);

}  // namespace cb::decompile::asm_expr
