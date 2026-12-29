// What the compiler says about a source, and where.
#pragma once

#include <cstddef>
#include <cstdint>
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
    void push_warnings();    // #pragma warning(push), of later compilers
    void pop_warnings();

    const std::vector<Diagnostic>& all() const { return all_; }
    std::size_t errors() const { return errors_; }
    // As cl writes it: `file.c(12) : error C2065: 'x' : undeclared identifier`.
    std::string text_of(const Diagnostic& d) const;

    // While a guess is tried (is it a declaration or an expression? does this template fit?) nothing is said; what would have been is counted.
    class Silence {
    public:
        explicit Silence(Diagnostics& d) : diagnostics_(d), before_(d.errors_), count_(d.all_.size()) {}
        ~Silence();
        Silence(const Silence&) = delete;
        Silence& operator=(const Silence&) = delete;
        bool failed() const { return diagnostics_.errors_ != before_; }

    private:
        Diagnostics& diagnostics_;
        std::size_t before_, count_;
    };

private:
    struct Rule {
        int number;
        Treatment how;
    };
    Treatment treatment(int number) const;

    const Files* files_;
    std::vector<Diagnostic> all_;
    std::vector<Rule> rules_;               // the last for a number holds
    std::vector<std::size_t> pushed_;
    std::size_t errors_ = 0;
    int warning_level_ = 1;
    bool warnings_are_errors_ = false;
};

}  // namespace cb::build::front
