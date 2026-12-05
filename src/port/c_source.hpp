// port/c_source.hpp -- reading old C: the scanners the port's passes share.
//
// Everything here works on C text whose strings, character constants and comments have been blanked
// (cb::base::ctext::blank) unless it says otherwise, at byte offsets, and never looks inside a literal. A "line" is
// a piece of the text split at '\n' (empty pieces kept, so line numbers are the file's). Old-style C is the
// subject: `f(a, b) int a; char *b; { ... }` definitions, declarations without prototypes.
#pragma once

#include <cstddef>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "core/bytes.hpp"
#include "core/regex.hpp"
#include "port/pre_ansi_types.hpp"

namespace cb::port::pre_ansi {

using Files = OrderedMap<std::string, std::string>;   // file name -> text, in the order the program lists them

// ---- vocabulary ------------------------------------------------------------------------------------------------
bool is_keyword(std::string_view word);     // a C keyword (the old compilers' set)
bool is_type_word(std::string_view word);   // a word a declaration's type is made of (int, char, struct, FILE, int16_t ...)

// Whether the port's rule `name` runs. The rules the MS C 3.00 port brought each have a name; the environment
// variable CB_PORT_RULES turns them on or off over the defaults, comma separated (`+rule` or `rule` on, `-rule`
// off, `+all` / `-all` every one) -- a regression's bisection.
bool rule_enabled(std::string_view name);

// ---- lines and braces --------------------------------------------------------------------------------------------
std::vector<std::string> split_lines(std::string_view text);   // at '\n'; "" gives one empty line
std::string join_lines(const std::vector<std::string>& lines);
// The brace depth at the start of each line.
std::vector<int> brace_depths(const std::vector<std::string>& code_lines);
// The index of the '}' that closes the '{' at `open` in blanked code, or code.size() if it never closes.
std::size_t match_brace(std::string_view code, std::size_t open);

// ---- text helpers the scanners need (the idioms of the regexes they replace) ------------------------------------
bool is_word_char(char c);                                     // [A-Za-z0-9_]
std::string collapse_space(std::string_view s);                // every run of whitespace one space
// The first place at or after `from` where `word` stands as a whole word ([A-Za-z0-9_] on neither side), or npos.
std::size_t find_word(std::string_view text, std::string_view word, std::size_t from = 0);
// `s` as a regex matching exactly it (the idiom of re.escape); a space is `\s+` when `spaces_flex` is set.
std::string regex_quote(std::string_view s, bool spaces_flex = false);
// The leading whitespace of a line.
std::string_view indent_of(std::string_view line);

// A pattern in which the placeholder "@@" stands for one identifier of the program (a variable, a function, a
// parameter): the identifier is quoted and put in, and the pattern compiled. The name is part of the rule, so there is
// no pattern to compile once; callers use this once per complaint of the compiler, never per character or per line
// of a file. (NamedRegex, in old_c_scan.hpp, is the cached form for a pass that asks for many names.)
Regex name_regex(std::string_view pattern, std::string_view name);
// The same with two names: "@1@" and "@2@".
Regex name_regex(std::string_view pattern, std::string_view first, std::string_view second);

// The line (0-based) a byte offset of a text is on.
class LineIndex {
public:
    explicit LineIndex(std::string_view text);
    std::size_t line_of(std::size_t offset) const;

private:
    std::vector<std::size_t> starts_;
};

// ---- declarations -------------------------------------------------------------------------------------------------
// s split at `sep`, but not inside () or [].
std::vector<std::string_view> split_top(std::string_view s, char sep = ',');

struct Declarator {
    std::string name;   // the identifier
    std::string text;   // its whole declarator: `*a`, `b[3]`, `(*f)()`
};
struct Declaration {
    std::string base;                    // `register struct s`
    std::vector<Declarator> names;
};
// 'register struct s *a, b[3]' -> base type and [(a, "*a"), (b, "b[3]")]; empty if there is no name in it.
std::optional<Declaration> declarators(std::string_view decl);
// The same, with size_t among the words a type is made of (the structures' members are read so).
std::optional<Declaration> declarators(std::string_view decl, bool size_t_is_type);

// A parameter declared an array (`T a[]`, `T a[][3]`) as the pointer it is (`T *a`, `T (*a)[3]`), which a prototype
// can name before T is complete.
std::string array_param(std::string_view type, std::string_view name);

// ---- functions ----------------------------------------------------------------------------------------------------
struct Definition {
    Fn fn;
    std::size_t first = 0;   // first line (the line before the name when the type stands alone there)
    std::size_t open = 0;    // the line of its '{'
    std::size_t last = 0;    // its last line
};
// The old-style definitions of a file (`f(a, b) int a; { ... }`).
std::vector<Definition> definitions(const std::vector<std::string>& lines, const std::vector<std::string>& code);

// A function defined in a text. Lines are 0-based; `first` is the line before the name when the type stands alone
// there (old style), `last` the line of the closing '}' (the file's last line when the braces never close).
struct NamedDefinition {
    std::string name;
    std::size_t first = 0, open = 0, last = 0;
};
// The function definitions of a file in new style (`int f(int a)` with the '{' on the next line, as the port writes
// them), from its blanked code lines.
std::vector<NamedDefinition> definitions_any(const std::vector<std::string>& code);
// The old-style definitions of a file, as `definitions` finds them, without reading their parameters' types.
std::vector<NamedDefinition> old_definitions(const std::vector<std::string>& code);

// ---- calls ---------------------------------------------------------------------------------------------------------
struct Span {
    std::size_t begin = 0, end = 0;   // [begin, end) in the text it came from
    std::size_t size() const { return end - begin; }
};
// The arguments of the first call of `fn` on the line. With `partial`, a call that goes on to the next line gives
// the arguments whole on this one.
std::optional<std::vector<Span>> call_args(std::string_view line, std::string_view fn, bool partial = false);
// The innermost call on the line with an argument at `col`.
struct CallAt {
    std::string function;
    std::size_t index = 0;   // which argument
    Span span;
};
std::optional<CallAt> call_at(std::string_view line, std::size_t col);
// The arguments of every call of `fn` in a body, a call that runs out of text giving those it had.
std::vector<std::vector<Span>> calls_of(std::string_view body, std::string_view fn);
// Where every call of `fn` starts in the text (the name a whole word, then optional whitespace and '('), in order.
std::vector<std::size_t> call_starts(std::string_view text, std::string_view fn);
// The start of the postfix expression that ends just before `at` (the `->` of a member); empty if the brackets
// before it do not balance.
std::optional<std::size_t> object_before(std::string_view line, std::size_t at);
// 'register char *name' -> 'char *' (the type alone, for a cast)
std::string abstract_type(std::string_view decl, std::string_view name);
// Whether a parameter is only ever tested (if (p), !p, p && q): a pointer given for it may be p != 0.
bool only_tested(std::string_view body, std::string_view name);

// Whether the variable is computed with as a number somewhere in the code (n /= 2, n * v, n << 1, n & 7, n % k,
// compared with a constant, an index).
bool used_as_number(std::string_view code, std::string_view var);

// ---- a text read once ------------------------------------------------------------------------------------------------
// A text with its code blanked and its functions found, kept so that the questions asked of one text during a round of
// mending are answered from one reading of it.
class SourceIndex {
public:
    explicit SourceIndex(std::string text);

    const std::string& text() const { return text_; }
    const std::string& code() const { return code_; }   // the text with its literals and comments blanked
    const std::vector<std::string>& code_lines() const { return code_lines_; }
    // Every function: new style first, then old style (a definition with its parameters declared after the head).
    const std::vector<NamedDefinition>& functions() const { return functions_; }
    // The function line `line` (1-based, as a compiler counts) is in.
    const NamedDefinition* enclosing(std::size_t line) const;
    // Whether the function declares `var` itself, as a parameter or a local.
    bool declares_local(const NamedDefinition& fn, std::string_view var) const;

private:
    std::string text_;
    std::string code_;
    std::vector<std::string> code_lines_;
    std::vector<NamedDefinition> functions_;
};

// ---- structures -----------------------------------------------------------------------------------------------------
// {member: [the structures that have it]} of every structure the texts define, as "struct tag" / "union tag". A member
// keeps the place it was first seen at, and its structures the order of the texts (insertion order is the meaning:
// the first structure that has the member and is visible to a file is the one a cast names).
using StructMembers = OrderedMap<std::string, std::vector<std::string>>;
StructMembers struct_members(const std::vector<std::string_view>& texts);

// The offset just after the '{' of the first `struct tag {` (or `union tag {`; `keyword` says which) in blanked code, or
// npos.
std::size_t find_tag_body(std::string_view code, std::string_view keyword, std::string_view tag);

// The struct and union tags a type may name bare.
using TagSet = std::set<std::string, std::less<>>;
// A type as a compiler wrote it, for a cast or a declaration of the port's (MSVC leaves out the word struct): the tags
// in `tags` get their `struct` back.
std::string ctype(std::string_view type, const TagSet& tags = {});

// ---- literals ---------------------------------------------------------------------------------------------------------
// The bytes of a C string literal ("a\0b" "c") as the compiler made them: the escapes read, the terminating 0 left
// out. A character past Latin-1 is '?'. Throws cb::ParseError on a \x escape without two hex digits; an escape C does not have is kept as written.
Bytes c_string_bytes(std::string_view literal);

}  // namespace cb::port::pre_ansi
