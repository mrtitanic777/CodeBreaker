#include <algorithm>
#include <cstdio>
#include <exception>
#include <format>
#include <optional>

#include "build/nmake.hpp"
#include "build/switch_word.hpp"
#include "core/bytes.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/text.hpp"
#include "failure.hpp"
#include "makefile.hpp"
#include "maker.hpp"

namespace cb::build::nmake {
namespace {

constexpr std::string_view kUsage =
    "Usage:  nmake @commandfile\n"
    "        nmake [options] [/f makefile] [/x stderrfile] [macrodefs] [targets]\n"
    "\n"
    "Options:\n"
    "\n"
    "/A  make all targets                      /N  show the commands, run none\n"
    "/B  make those of the same time too       /NOLOGO  taken, does nothing\n"
    "/C  no messages of nmake's own            /P  show macros, rules and targets\n"
    "/D  show the times of the files           /Q  only tell by the exit code whether something is old\n"
    "/E  the environment before the makefile   /R  without TOOLS.INI and the rules that are always there\n"
    "/I  go on after errors                    /S  do not show the commands\n"
    "/K  after an error make what can be made  /T  only set the times of the files\n"
    "/HELP, /?  this text\n";

struct Line {
    std::vector<std::string> makefiles, targets;
    std::vector<std::pair<std::string, std::string>> macros;
    std::optional<std::string> error_file;
    Switches switches;
    bool asks_for_help = false;
};

class LineReader {
public:
    LineReader(Line& into, const std::filesystem::path& folder) : line_(into), folder_(folder) {}

    void read(const std::vector<std::string>& words) {
        for (std::size_t i = 0; i < words.size(); ++i) {
            const std::string& w = words[i];
            const auto next = [&](const std::string& rest, int number, const char* text) {
                if (!rest.empty()) return rest;
                if (++i >= words.size()) throw Failure(number, text);
                return words[i];
            };
            if (w.empty()) continue;
            if (w[0] == '@') {
                const std::filesystem::path path = path_of(folder_, w.substr(1));
                std::error_code error;
                if (!std::filesystem::is_regular_file(path, error)) throw Failure(1052, std::format("file '{}' not found", w.substr(1)));
                std::vector<std::string> inside;
                for (const std::string& one : names_in(fs::read_text(path)))
                    if (one != "\\") inside.push_back(unquoted(one));
                read(inside);
            } else if (is_switch_word(w)) {
                const std::string name = text::upper(w.substr(1));
                if (name == "NOLOGO") line_.switches.no_logo = true;
                else if (name == "HELP" || name == "?") line_.asks_for_help = true;
                else if (name.starts_with("F")) line_.makefiles.push_back(next(w.substr(2), 1061, "/F option requires a filename"));
                else if (name.starts_with("X")) line_.error_file = next(w.substr(2), 1062, "missing filename with /X option");
                else letters(name);
            } else if (const std::size_t equals = w.find('='); equals != std::string::npos && equals > 0) {
                line_.macros.emplace_back(w.substr(0, equals), w.substr(equals + 1));
            } else {
                line_.targets.push_back(w.find(' ') == std::string::npos ? w : '"' + w + '"');
            }
        }
    }

    void letters(const std::string& all) {
        for (const char c : all) {
            bool* const one = line_.switches.of(c);
            if (one == nullptr) throw Failure(1065, std::format("invalid option '{}'", text::lower(std::string(1, c))));
            *one = true;
        }
    }

private:
    static std::string unquoted(std::string s) {
        std::erase(s, '"');
        return s;
    }
    Line& line_;
    const std::filesystem::path& folder_;
};

// The part of TOOLS.INI that is NMAKE's.
std::string own_part(const std::string& text) {
    std::string out;
    bool is_own = false;
    for (std::size_t at = 0; at < text.size();) {
        const std::size_t end = std::min(text.find('\n', at), text.size());
        const std::string line = text.substr(at, end - at);
        at = end + 1;
        if (line.starts_with("[")) {
            is_own = text::lower(line).find("nmake") != std::string::npos;
            out += '\n';
        } else {
            out += (is_own ? line : std::string()) + "\n";
        }
    }
    return out;
}

void show(const Surroundings& s, const Macros& macros, const Makefile& makefile) {
    std::string out = "\nMACROS:\n\n";
    for (const auto& [name, value] : macros.all()) out += std::format("{:>13} = {}\n", name, value);
    const auto commands = [&](const std::vector<Command>& all) {
        out += "\tcommands:\t";
        for (std::size_t i = 0; i < all.size(); ++i) out += (i == 0 ? "" : "\n\t\t\t") + all[i].text;
        out += "\n";
    };
    out += "\nINFERENCE RULES:\n\n";
    for (const Rule& r : makefile.rules) {
        const auto folder = [](const std::string& f) { return f.empty() ? std::string() : '{' + f + '}'; };
        out += folder(r.from_folder) + r.from + folder(r.to_folder) + r.to + ":\n";
        commands(r.commands);
        out += "\n";
    }
    out += ".SUFFIXES:";
    for (const std::string& x : makefile.suffixes) out += " " + x;
    out += "\n\nTARGETS:\n\n";
    for (const Target& t : makefile.targets) {
        out += t.name + (t.is_double ? "::\n" : ":\n");
        for (const Block& b : t.blocks) {
            out += "\tdependents:\t";
            for (const std::string& d : b.dependents) out += d + " ";
            out += "\n";
            commands(b.commands);
        }
        out += "\n";
    }
    s.out(out);
}

int make_all(const Line& line, const Surroundings& s) {
    Macros macros([&s](std::string_view name) { return s.variable(name); }, line.switches.environment_first);
    Makefile makefile;
    makefile.switches = line.switches;
    macros.means_nothing = [&s](const std::string& written) { s.err(std::format("NMAKE : warning U4006: special macro undefined : '{}'\n", written)); };
    macros.set("MAKE", "NMAKE", Origin::Predefined);
    macros.set("MAKEDIR", written(s.folder), Origin::Predefined);
    for (const auto& [name, value] : line.macros) macros.set(name, value, Origin::CommandLine);
    macros.set("MAKEFLAGS", line.switches.letters(), Origin::CommandLine);

    Shell shell(s, macros, makefile.switches);
    const Reading reading{macros, makefile, s.folder, s.variable("INCLUDE").value_or(""), [&](const std::string& command) { return shell.run(command).code; },
                          [&](const std::string& text) { s.out(text + "\n"); }, [&](int number, const std::string& text) { s.err(std::format("NMAKE : warning U{}: {}\n", number, text)); }};
    std::error_code error;
    if (!line.switches.no_rules) {
        add_predefined_rules(reading);
        std::filesystem::path tools = s.folder / "TOOLS.INI";
        if (!std::filesystem::is_regular_file(tools, error)) tools = path_of(s.folder, s.variable("INIT").value_or("")) / "TOOLS.INI";
        if (std::filesystem::is_regular_file(tools, error)) read_makefile(reading, "TOOLS.INI", own_part(fs::read_text(tools)));
    }
    std::vector<std::string> files = line.makefiles;
    if (files.empty() && std::filesystem::is_regular_file(s.folder / "makefile", error)) files = {"makefile"};
    if (files.empty() && std::filesystem::is_regular_file(s.folder / "Makefile", error)) files = {"Makefile"};
    for (const std::string& f : files) {
        const std::filesystem::path path = path_of(s.folder, f);
        if (!std::filesystem::is_regular_file(path, error)) throw Failure(1052, std::format("file '{}' not found", f));
        read_makefile(reading, f, fs::read_text(path));
    }
    if (makefile.switches.prints) show(s, macros, makefile);

    std::vector<std::string> targets = line.targets;
    if (targets.empty()) {
        if (files.empty()) throw Failure(1064, "MAKEFILE not found and no target specified");
        targets = makefile.first;
    }
    Maker maker(s, macros, makefile);
    bool is_whole = true;
    for (const std::string& t : targets) is_whole &= maker.make(t);
    if (makefile.switches.only_asks) return maker.is_something_old() ? 255 : 0;
    return is_whole ? 0 : 1;
}

}  // namespace

Surroundings Surroundings::of_this_process() {
    Surroundings s;
    s.folder = std::filesystem::current_path();
    s.variable = [](std::string_view name) { return env::inherited(name); };
    const auto write = [](std::FILE* to, std::string_view text) {
        std::fwrite(text.data(), 1, text.size(), to);
        std::fflush(to);        // (the programs that are run write there too)
    };
    s.out = [write](std::string_view text) { write(stdout, text); };
    s.err = [write](std::string_view text) { write(stderr, text); };
    s.shows_at_once = true;
    return s;
}

int run(const std::vector<std::string>& arguments, const Surroundings& given) {
    Surroundings s = given;
    try {
        Line line;
        LineReader reader(line, given.folder);
        if (const auto flags = given.variable("MAKEFLAGS"))
            for (const char c : *flags)
                if (bool* const one = line.switches.of(c)) *one = true;
        reader.read(arguments);
        if (line.asks_for_help) {
            s.out(kUsage);
            return 0;
        }
        if (line.error_file && *line.error_file == "-") {
            s.err = s.out;
        } else if (line.error_file) {
            const std::filesystem::path path = path_of(given.folder, *line.error_file);
            fs::write_text(path, "");
            s.shows_at_once = false;
            s.err = [path](std::string_view text) { fs::append_file(path, to_bytes(text)); };
        }
        return make_all(line, s);
    } catch (const Failure& f) {
        s.err(f.line());
        return 2;
    } catch (const std::exception& e) {
        s.err(std::format("NMAKE : fatal error : {}\nStop.\n", e.what()));
        return 2;
    }
}

}  // namespace cb::build::nmake
