// What the compiler says about a source, and where.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <utility>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace cb::build::front {

// A place in a source: a file by its number in Files, a line and a column from 1 on. Line 0: no place.
struct Position {
    std::uint32_t file = 0;
    std::uint32_t line = 0;
    std::uint32_t column = 0;

    bool is_known() const { return line != 0; }
    friend bool operator==(const Position&, const Position&) = default;
};

// The files a translation unit is read from, each by the name it is reported with (a #line gives another).
class Files {
public:
    std::uint32_t add(std::string_view name);   // (the same number for the same name)
    const std::string& name(std::uint32_t file) const { return names_[file]; }
    std::size_t size() const { return names_.size(); }

private:
    std::vector<std::string> names_;
};

enum class Severity : std::uint8_t { Message, Note, Warning, Error, Fatal };

struct Diagnostic {
    Severity severity = Severity::Error;
    int number = 0;          // Microsoft's number for it (2065: C2065), as #pragma warning names it; 0: it has none
    int level = 0;           // Warning: shown from /W1 ... /W4 on
    Position at;
    std::string text;
};

// A fault after which reading on makes no sense.
class FatalError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

class Diagnostics {
public:
    explicit Diagnostics(const Files& files) : files_(&files) {}

    void error(Position at, int number, std::string text);
    void warning(Position at, int number, int level, std::string text);
    // One that may be said later; none: nobody is to hear of it.
    std::optional<Diagnostic> warning_made(Position at, int number, int level, std::string text) const;
    void add(Diagnostic d);
    void note(Position at, std::string text);
    void message(std::string text);     // #pragma message: as it is
    [[noreturn]] void fatal(Position at, int number, std::string text);

    // /W<level>, /WX and #pragma warning.
    enum class Treatment : std::uint8_t { Default, Disabled, Once, AsError };
    void set_warning_level(int level) { warning_level_ = level; }
    void set_warnings_are_errors(bool on) { warnings_are_errors_ = on; }
    void treat(int number, Treatment how);
    void set_level(int number, int level);      // #pragma warning(3 : 4100): said again, and from this level on
    void push_warnings();    // #pragma warning(push), of later compilers
    void pop_warnings();

    // A file is taken apart into its tokens before the first of them is understood. What is said meanwhile keeps the number of tokens there were,
    // and so do the treatments: each holds from its line on.
    void count_with(std::function<std::size_t()> tokens) { tokens_ = std::move(tokens); }
    void begin_again();                                             // the tokens are looked at now: from the first treatments on
    void reach(std::size_t taken, std::size_t looked_at);           // so many tokens are behind us, and what is said of so many is due
    void finish() { reach(SIZE_MAX, SIZE_MAX); }
    std::size_t treatments() const { return now_; }                 // those that hold here
    std::size_t treatments_at(std::size_t token) const;             // those that hold for this one, not before the present ones
    std::size_t treatments_ahead() const { return treatments_at(looked_at_); }      // those that hold for the token looked at
    void go_to(std::size_t treatments) { now_ = treatments; }       // (for what is said of a function later)

    const std::vector<Diagnostic>& all() const { return all_; }
    std::size_t errors() const { return errors_; }
    // As cl writes it: `file.c(12) : error C2065: 'x' : undeclared identifier`.
    std::string text_of(const Diagnostic& d) const;

    // While a guess is tried (is it a declaration or an expression? does this template fit?) nothing is said; what would have been is counted.
    class Silence {
    public:
        explicit Silence(Diagnostics& d) : diagnostics_(d), before_(d.errors_), count_(d.all_.size()), places_(d.places_.size()) { ++d.silent_; }
        ~Silence();
        Silence(const Silence&) = delete;
        Silence& operator=(const Silence&) = delete;
        bool failed() const { return diagnostics_.errors_ != before_; }

    private:
        friend class Diagnostics;
        Diagnostics& diagnostics_;
        std::size_t before_, count_, places_;
    };

private:
    struct Rule {
        Treatment how = Treatment::Default;
        int level = 0;                      // 0: the warning's own
    };
    struct Rules {
        std::size_t from = 0;               // so many tokens come before them
        std::map<int, Rule> all;
    };
    Rule rule(int number) const;
    Rules& new_rules();                     // the present ones, to be changed
    void keep(Diagnostic d);
    void say_next();                        // of those due

    const Files* files_;
    std::vector<Diagnostic> all_;
    std::vector<Rules> rules_{Rules{}};     // in the order of the file
    std::size_t now_ = 0;                   // which of them hold
    std::vector<std::map<int, Rule>> pushed_;
    std::function<std::size_t()> tokens_;
    std::vector<std::size_t> places_;       // of those in `all_`, while there are only tokens
    std::vector<std::pair<std::size_t, Diagnostic>> due_;      // the next one last
    std::size_t looked_at_ = 0;
    int silent_ = 0;
    std::size_t errors_ = 0;
    int warning_level_ = 1;
    bool warnings_are_errors_ = false;
};

}  // namespace cb::build::front
