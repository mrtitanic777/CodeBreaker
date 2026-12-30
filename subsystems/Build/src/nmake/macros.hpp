// The macros of a makefile: $(NAME), $(NAME:from=to), and those of the target that is made ($@, $**, ...).
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cb::build::nmake {

// What the macros of a target stand for.
struct TargetMacros {
    std::string target;                     // $@
    std::vector<std::string> all;           // $**
    std::vector<std::string> newer;         // $?
    std::optional<std::string> source;      // $<: what a rule for file name extensions makes it from
};

// Where a macro was given; the later one holds against the earlier ones.
enum class Origin : std::uint8_t { Predefined, Environment, Makefile, EnvironmentFirst, CommandLine };

class Macros {
public:
    using Variable = std::function<std::optional<std::string>(std::string_view)>;
    explicit Macros(Variable variable, bool environment_first) : variable_(std::move(variable)), environment_first_(environment_first) {}

    void set(const std::string& name, std::string value, Origin origin);
    void remove(const std::string& name);
    bool is_defined(const std::string& name) const { return find(name) != nullptr; }

    // Told of a target's macro that stands where it means nothing.
    std::function<void(const std::string& written)> means_nothing;

    // All macros worked out, "$$" made "$"; a target's own macros are empty.
    std::string expand(std::string_view text) const { return expand(text, Mode::Whole, nullptr); }
    // As a command is read: a target's own macros and "$$" stay, for in_target.
    std::string expand_all_but_the_targets(std::string_view text) const { return expand(text, Mode::Command, nullptr); }
    // The rest of it, when the target is made.
    std::string expand_in_target(std::string_view text, const TargetMacros& of) const { return expand(text, Mode::Target, &of); }

    // The variables that were changed, as programs are to see them.
    const std::map<std::string, std::string>& changed_variables() const { return changed_; }
    // Every macro of the makefile, the command line and those that are always there, for /P.
    std::vector<std::pair<std::string, std::string>> all() const;

private:
    enum class Mode : std::uint8_t { Whole, Command, Target };
    struct Macro {
        std::string value;
        Origin origin;
        bool is_removed = false;
    };
    const Macro* find(const std::string& name) const;
    std::string expand(std::string_view text, Mode mode, const TargetMacros* of) const;
    std::string value_of(const std::string& name, Mode mode) const;
    // Whether `name` stands in `value`, or in the macros that are in it.
    bool leads_to(const std::string& value, const std::string& name, std::vector<std::string>& seen) const;
    static std::optional<std::string> of_target(std::string_view name, const TargetMacros& of);

    Variable variable_;
    bool environment_first_;
    mutable std::map<std::string, Macro> macros_;       // (a variable of the environment comes in when it is first asked for)
    std::map<std::string, std::string> changed_;
    mutable std::vector<std::string> open_;             // the macros that are being worked out
};

// "a.c "b c.c" d.c" as its names, the quotes left on.
std::vector<std::string> names_in(std::string_view text);

}  // namespace cb::build::nmake
