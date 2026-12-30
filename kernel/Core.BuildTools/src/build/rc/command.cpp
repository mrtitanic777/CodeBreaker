#include "build/rc/command.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string_view>
#include <utility>
#include <variant>

#include "build/rc/bind.hpp"
#include "build/rc/command_line.hpp"
#include "build/rc/compiler.hpp"
#include "build/rc/resource_file.hpp"
#include "core/fs.hpp"
#include "core/text.hpp"

namespace cb::build::rc {
namespace {

constexpr int kFailed = 1;

// The name of the script as Microsoft's RC says it, and as __FILE__ has it: in capitals. (Not its folder: files are looked for there.)
std::string shown_script(const std::string& path) {
    const std::size_t slash = path.find_last_of("/\\:");
    const std::size_t name = slash == std::string::npos ? 0 : slash + 1;
    return path.substr(0, name) + text::upper(std::string_view(path).substr(name));
}

// The kinds as /v of 2.0 names them.
std::string shown_kind(const Name& kind) {
    constexpr std::array<std::string_view, 17> kNames = {"",     "CURSOR",      "BITMAP", "ICON",         "MENU",         "DIALOG", "STRING",     "FONTDIR", "FONT",
                                                         "ACCELERATOR", "RCDATA", "MESSAGETABLE", "GROUP_CURSOR", "",       "GROUP_ICON", "",        "VERSION"};
    if (const auto* text = std::get_if<std::string>(&kind)) return *text;
    const std::uint16_t number = std::get<std::uint16_t>(kind);
    if (number == static_cast<std::uint16_t>(Kind::DialogInclude)) return "DLGINCLUDE";
    return number < kNames.size() && !kNames[number].empty() ? std::string(kNames[number]) : std::to_string(number);
}

class Command {
public:
    Command(const CommandLine& line, const Host& host) : line_(line), host_(host), folders_(line.folders) {
        if (!line.ignores_include) folders_.insert(folders_.end(), host.folders.begin(), host.folders.end());
    }

    Ran run() {
        if (!line_.warning.empty()) say(line_.warning);
        const std::optional<Bytes> res = line_.is_bound_only ? given_res() : made_res();
        if (!res || (!line_.program.empty() && !put_in_program(*res))) ran_.exit_code = kFailed;
        return std::move(ran_);
    }

private:
    void say(std::string_view text) { ran_.out.append(text) += '\n'; }
    void tell(std::string_view text) {
        if (line_.is_verbose) say(text);
    }
    bool is_32() const { return line_.options.is_32; }
    // The name of a file that was read, with a dot for each resource.
    void tell_progress(const std::string& name, const Bytes& res) { tell(text::upper(name) + std::string(entries_of(res, is_32()).value_or(std::vector<Entry>()).size(), '.')); }
    std::optional<Bytes> given_res();
    std::optional<Bytes> made_res();
    bool put_in_program(const Bytes& res);
    // A file that a script names: beside the caller, else in the folders for #include.
    std::optional<Bytes> named(const std::string& name) const {
        if (auto here = host_.read(name)) return here;
        for (const std::string& folder : folders_)
            if (auto there = host_.read(fs::to_text(fs::from_text(folder) / fs::from_text(name)))) return there;
        return std::nullopt;
    }

    const CommandLine& line_;
    const Host& host_;
    std::vector<std::string> folders_;
    Ran ran_;
};

std::optional<Bytes> Command::given_res() {
    if (line_.res.empty()) {                        // (a program alone)
        tell(text::upper(line_.program));
        return Bytes();
    }
    tell("Reading " + text::upper(line_.res));
    std::optional<Bytes> res = host_.read(line_.res);
    if (res) tell_progress(line_.res, *res);
    else say("RC : fatal error RW1024: Couldn't open " + text::upper(line_.res));
    return res;
}

std::optional<Bytes> Command::made_res() {
    const std::string script = shown_script(line_.script);
    const std::optional<Bytes> text = host_.read(line_.script);
    if (!text) {
        say(is_32() ? "RC : fatal error RC1110: could not open " + script : "RC : fatal error RW1010: Could not open " + script);
        return std::nullopt;
    }
    tell("Creating " + text::upper(line_.res));
    const Preprocessed ready = line_.options.is_of_module ? Preprocessed{std::string(as_text(*text)), {}} : preprocess(std::string(as_text(*text)), script, {line_.definitions, folders_}, line_.options, host_.read);
    for (const std::string& s : ready.said) say(s);
    if (!ready.text) {
        if (!is_32()) say("RC : fatal error RW1016: RC terminating after preprocessor errors");
        return std::nullopt;
    }
    Compiled made = compile(*ready.text, script, line_.options, [this](const std::string& name) { return named(name); });
    for (const std::string& s : made.said) say(s);
    if (!made.res) return std::nullopt;
    if (!is_32()) tell_progress(line_.script, *made.res);
    if (line_.is_verbose && is_32())
        for (const Entry& e : entries_of(*made.res, true).value_or(std::vector<Entry>()))
            say(std::format("Writing {}:{},\tlang:0x{:x},\tsize {}", shown_kind(e.heading.kind),
                            std::holds_alternative<std::string>(e.heading.name) ? std::get<std::string>(e.heading.name) : std::to_string(std::get<std::uint16_t>(e.heading.name)),
                            e.heading.language, e.data.size()));
    if (!host_.write(line_.res, *made.res)) {
        say(is_32() ? "RC : fatal error RC1109: error creating " + line_.res : "RC : fatal error : cannot write " + line_.res);
        return std::nullopt;
    }
    return std::move(made.res);
}

bool Command::put_in_program(const Bytes& res) {
    const auto failed = [&](std::string_view why) {
        say(std::format("RC : fatal error RW1030: {}: {}", line_.program, why));
        return false;
    };
    const std::optional<Bytes> program = host_.read(line_.program);
    if (!program) return failed("Unable to open");
    const Bound bound = put_in(*program, res, line_.binding);
    if (bound.is_no_program) return failed(bound.fault);
    for (const Bound::Line& l : bound.said) l.is_warning ? say(l.text) : tell(l.text);
    if (!bound.program) {
        say(bound.fault);
        return false;
    }
    return host_.write(line_.program, *bound.program) || failed("cannot be written");
}

}  // namespace

Ran run_command(const std::vector<std::string>& arguments, bool is_32, const Host& host) {
    const CommandLine line = parse_command_line(arguments, is_32);
    if (!line.said.empty()) return {line.exit_code, line.said + (line.said.ends_with('\n') ? "" : "\n")};
    return Command(line, host).run();
}

}  // namespace cb::build::rc
