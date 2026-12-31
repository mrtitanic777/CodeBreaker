// #include, #define, #if and what else starts with a #; the result is one list of tokens.
#pragma once

#include <ctime>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "build/front/source.hpp"
#include "build/front/token.hpp"
#include "build/front/unit.hpp"

namespace cb::build::front {

// A file's text by its path; nothing when there is none.
using ReadFile = std::function<std::optional<std::string>(const std::string& path)>;
// When the file was last changed; nothing when that is not known.
using ChangedAt = std::function<std::optional<std::time_t>(const std::string& path)>;

class Preprocessor {
public:
    Preprocessor(Unit& unit, ReadFile read, std::vector<std::string> include_folders = {});

    // /D: `NAME`, `NAME=text`; /U.
    void define(std::string_view definition);
    void undefine(std::string_view name);
    void undefine_predefined();     // /u: all but __LINE__, __FILE__, __DATE__, __TIME__, __TIMESTAMP__ and __cplusplus
    void ask_for_times(ChangedAt changed) { changed_ = std::move(changed); }     // for __TIMESTAMP__

    TokenList run(std::string_view text, const std::string& path);

private:
    struct Macro {
        enum class Kind : std::uint8_t { Written, Line, File, Date, Time, TimeStamp };
        Kind kind = Kind::Written;
        bool takes_arguments = false;
        bool is_busy = false;                   // it is being replaced
        std::vector<Name> parameters;
        std::vector<Token> body;
    };
    // Tokens that are read before the source goes on.
    struct Frame {
        std::vector<Token> tokens;
        std::size_t at = 0;
        std::shared_ptr<Macro> macro;           // whose replacement they are
        bool ends_here = false;                 // End behind the last, not what is below
    };
    struct Group {                              // #if ... #endif
        Position at;
        bool is_read = false;
        bool was_read = false;                  // one of its parts
        bool is_outer_read = true;
        bool had_else = false;
    };
    // Whether a file's whole text stands in one `#ifndef NAME`. Such a file need not be read again while NAME is defined.
    enum class Guard : std::uint8_t { Unseen, Directive, Inside, Closed, None };
    struct Open {
        std::unique_ptr<Source> source;
        std::string path;
        std::size_t groups = 0;                 // how many were open when it began
        Guard guard = Guard::Unseen;
        Name guard_name = nullptr;
    };

    void define_predefined();
    Token from_source();                        // the next token of the files, no directives seen to
    Token raw();                                // of the frames, then of the files
    Token expanded();                           // macros replaced; LineEnd and End too
    bool replace(const Token& name, const std::shared_ptr<Macro>& macro);
    bool next_is_parenthesis();
    std::optional<std::vector<std::vector<Token>>> arguments(const Token& name, const Macro& macro);
    std::vector<Token> with_arguments(const Token& name, const Macro& macro, const std::vector<std::vector<Token>>& arguments);
    std::vector<Token> expand(std::vector<Token> tokens);
    Token is_defined(Token word);               // what `defined` in a condition gives
    Token behind_comment();                     // the end of the line that a pasted // stands in
    std::string time_stamp() const;
    Token text_of_tokens(const std::vector<Token>& tokens, char quote, Position at);

    std::vector<Token> line();                  // the rest of the directive's line
    void directive(Position at);
    void skip_group();
    void define_directive(Position at);
    void include_directive(Position at);
    void line_directive(std::vector<Token> tokens, Position at);
    void pragma_directive(Position at);
    void message_pragma(const std::vector<Token>& tokens, Position at);
    void warning_pragma(const std::vector<Token>& tokens, Position at);
    void conditional(std::string_view name, Position at);
    bool condition(std::vector<Token> tokens, Position at);
    void open(std::string text, const std::string& path);

    Unit& unit_;
    ReadFile read_;
    ChangedAt changed_;
    std::vector<std::string> folders_;
    std::unordered_map<Name, std::shared_ptr<Macro>> macros_;
    std::vector<Frame> frames_;
    std::vector<Token> pushed_;                 // tokens of the source that were looked at too early
    std::vector<Open> open_;
    std::vector<Group> groups_;
    std::unordered_set<std::string> once_;
    std::unordered_map<std::string, Name> guards_;   // the NAME of each file that stands in its `#ifndef NAME`
    TokenList out_;
    std::string date_, time_;
    std::optional<std::size_t> condition_;      // the frame of the #if that is worked out: `defined` is a word of its own
};

// The tokens written as a source again: cl's /E, or /EP without the #line lines.
std::string text_of(const Unit& unit, const TokenList& tokens, bool with_lines);

}  // namespace cb::build::front
