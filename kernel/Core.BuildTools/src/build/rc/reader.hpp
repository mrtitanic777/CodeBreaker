// A resource script read word by word, after the preprocessor (or without one: comments and what script_text.hpp hides are understood here as well).
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "build/rc/messages.hpp"
#include "build/rc/options.hpp"

namespace cb::build::rc {

// A text of the script, its escapes read: bytes, or with L"" characters of 16 bits.
struct Text {
    std::string narrow;
    std::u16string wide;
    bool is_wide = false;

    std::size_t size() const { return is_wide ? wide.size() : narrow.size(); }
    // As characters of 16 bits, by the script's code page.
    std::u16string characters(int code_page) const;
};

// A resource's name or kind: a number, or a text.
using Name = std::variant<std::uint16_t, std::string>;

struct Number {
    std::uint32_t value = 0;
    bool is_long = false;           // written with an L
};

class Reader {
public:
    Reader(std::string script, std::string file, const Options& options);

    const Options& options() const { return options_; }

    // ---- raw words, up to the next blank: names, kinds, memory words, files ----
    bool at_end();
    std::string raw_word();                         // empty at the end
    std::string look_raw_word();
    bool skip_raw_word(std::string_view word);      // whatever its case
    Name name();                                    // as raw_word() has it, a number read, letters made capitals
    // A menu's name in a dialog: its letters stay as they are.
    Name name_as_written();
    std::string file_name();
    const std::string& last_raw_word() const { return last_word_; }
    bool at_data();                                 // { or BEGIN comes next

    // ---- words of the statements ----
    // One that no resource compiler knows is a fault of its own where a value is expected, see stop_here().
    bool at_word(std::string_view word);
    bool skip_word(std::string_view word);
    std::string look_word();                        // of the next token when it is a word, else empty
    bool at_mark(char mark);
    bool skip_mark(char mark);
    bool skip_comma() { return skip_mark(','); }
    bool at_text();
    bool at_number();                               // or what begins an expression
    bool skip_begin();
    bool at_block_end();                            // END, } or the end of the script
    bool skip_block_end();

    Text text();                                    // at_text() is true
    Text text(Say fault) { return at_text() ? text() : fail(fault); }
    // Numbers with + - | & ~ and parentheses, from left to right.
    Number expression();
    Number expression(Say fault) { return at_number() ? expression() : fail(fault); }
    std::uint16_t word_number(Say fault) { return static_cast<std::uint16_t>(expression(fault).value); }
    // The same for a style: NOT n takes bits away from what there is, `from` at the beginning. 16 bits know no sums here, only |.
    std::uint32_t style(std::uint32_t from, Say fault);
    bool at_style() { return at_number() || at_word("NOT"); }

    struct Failing {
        const Reader& reader;
        Say what;
        std::string argument;
        template <class T>
        [[noreturn]] operator T() const { reader.stop(what, argument); }    // (so that `return a ? b : fail(x)` can be written)
    };
    Failing fail(Say what) { return {*this, fault_here(what), shown()}; }
    [[noreturn]] void stop(Say what, const std::string& argument = {}) const { throw Fault{here(), what, argument}; }
    // With the word that stands here. RC says of a word nobody knows that it is unknown, unless a block or a list of statements is expected.
    [[noreturn]] void stop_here(Say what) {
        what = fault_here(what);
        stop(what, shown());
    }
    void warn(Say what, const std::string& argument = {}) { warnings_.push_back({here(), what, argument}); }
    const std::vector<Fault>& warnings() const { return warnings_; }
    Place here() const { return {file_, line_}; }

private:
    struct Token {
        enum class Kind : std::uint8_t { End, Word, Number, Text, Mark } kind = Kind::End;
        std::string spelling;       // of a word or a mark
        bool is_unknown = false;    // a word of no statement
        Number number;
        Text text;
    };

    char look(std::size_t ahead = 0) const { return at_ + ahead < script_.size() ? script_[at_ + ahead] : '\0'; }
    void skip_blanks();
    void directive();
    void put_back();                // a token that was only looked at, for a raw word to begin there
    const Token& peek();
    Token take();
    Token next();
    Number number_here();
    Text text_here(bool is_wide);
    std::string raw_text_here();
    Number primary();
    std::string shown();
    Say fault_here(Say what);
    Name name_of(std::string word) const;

    std::string script_;
    std::string file_;
    Options options_;
    std::size_t at_ = 0, line_ = 1;
    bool at_line_start_ = true;
    std::string last_word_;
    std::optional<Token> next_;
    struct {
        std::size_t at = 0, line = 1;
        std::string file;
        bool at_line_start = true;
    } before_next_;                 // where it was read from
    std::vector<Fault> warnings_;
};

}  // namespace cb::build::rc
