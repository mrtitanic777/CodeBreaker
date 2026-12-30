#include "maker.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <ctime>
#include <format>

#include "core/bytes.hpp"
#include "core/creation_time.hpp"
#include "core/fs.hpp"
#include "core/text.hpp"
#include "failure.hpp"

namespace cb::build::nmake {
namespace {

// The file name's end from its last point on, and what stands in front of it.
struct Parts {
    std::string folder, base, extension;
};
Parts parts_of(const std::string& written) {
    const std::string name = plain(written);
    const std::size_t end = name.find_last_of("\\/:");
    const std::size_t file = end == std::string::npos ? 0 : end + 1;
    const std::size_t dot = name.rfind('.');
    const std::size_t stop = dot == std::string::npos || dot < file ? name.size() : dot;
    return {name.substr(0, file), name.substr(file, stop - file), name.substr(stop)};
}

// `source\` and `source` are one folder, and "." is none.
std::string folder_key(std::string folder) {
    while (folder.size() > 1 && (folder.back() == '\\' || folder.back() == '/')) folder.pop_back();
    return folder == "." ? std::string() : key_of(folder);
}

// %s and %|dpfeF: the first dependent or parts of it. %% is one %.
std::string with_file_name(const std::string& text, const TargetMacros& of) {
    const std::string first = of.source ? *of.source : of.all.empty() ? std::string() : of.all.front();
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const auto next = [&](std::size_t n) { return i + n < text.size() ? text[i + n] : '\0'; };
        if (text[i] != '%') {
            out += text[i];
        } else if (next(1) == '%') {
            out += '%';
            ++i;
        } else if (!first.empty() && next(1) == 's' && std::isalnum(static_cast<unsigned char>(next(2))) == 0) {
            out += first;
            ++i;
        } else if (const std::size_t end = text.find_first_not_of("dpfe", i + 2); !first.empty() && next(1) == '|' && end != std::string::npos && text[end] == 'F') {
            const Parts p = parts_of(first);
            const std::string_view wanted = std::string_view(text).substr(i + 2, end - i - 2);
            const auto has = [&](char c) { return wanted.empty() || wanted.find(c) != std::string_view::npos; };
            const std::size_t colon = p.folder.find(':');
            const std::size_t drive = colon == std::string::npos ? 0 : colon + 1;
            if (has('d')) out += p.folder.substr(0, drive);
            if (has('p')) out += p.folder.substr(drive);
            if (has('f')) out += p.base;
            if (has('e')) out += p.extension;
            i = end;
        } else {
            out += '%';
        }
    }
    return out;
}

}  // namespace

Maker::Maker(const Surroundings& surroundings, Macros& macros, Makefile& makefile)
    : s_(surroundings), macros_(macros), makefile_(makefile), on_(makefile.switches), shell_(surroundings, macros, makefile.switches) {}

Maker::~Maker() {
    std::error_code error;
    for (const auto& [path, name] : to_delete_) {
        if (on_.only_shows) s_.out("\tdel " + name + "\n");
        else std::filesystem::remove(path, error);
    }
}

int Maker::warn(int number, const std::string& text) const {
    s_.err(std::format("NMAKE : warning U{}: {}\n", number, text));
    return number;
}

std::optional<Maker::Time> Maker::time_of(const std::string& name) const {
    std::error_code error;
    const std::filesystem::path path = path_of(s_.folder, name);
    // (a folder goes by when it was made, as with NMAKE: each file that is put into it would make it newer than the others there)
    if (std::filesystem::is_directory(path, error)) return fs::creation_time(path);
    const Time t = std::filesystem::last_write_time(path, error);
    return error ? std::nullopt : std::optional(t);
}

void Maker::show_time(const std::string& name, const std::optional<Time>& time, int depth) const {
    if (!on_.shows_times) return;
    const std::string start(2 * static_cast<std::size_t>(depth), ' ');
    if (!time) return s_.out(std::format("{}{:<16}target does not exist\n", start, name));
    const auto system = std::chrono::time_point_cast<std::chrono::seconds>(std::chrono::system_clock::now() + (*time - Time::clock::now()));
    s_.out(std::format("{}{:<28}{:%Y-%m-%d %H:%M:%S}\n", start, name, system));
}

bool Maker::is_newer(const State& dependent, const std::optional<Time>& than) const {
    if (!than || on_.all || dependent.was_made || !dependent.time) return true;
    return *dependent.time > *than || (on_.equal_too && *dependent.time == *than);
}

bool Maker::make(const std::string& name) {
    const State s = state_of(name, 1);
    if (!s.was_made && !s.has_failed && s.time && !is_something_old_ && !on_.no_messages && !on_.only_asks && time_of(name)) s_.out(std::format("'{}' is up-to-date\n", name));
    return !s.has_failed;
}

Maker::State Maker::state_of(const std::string& name, int depth) {
    const std::string key = key_of(name);
    if (const auto it = done_.find(key); it != done_.end()) return it->second;
    if (std::ranges::find(open_, key) != open_.end()) throw Failure(1071, std::format("cycle in dependency tree for target '{}'", name));
    open_.push_back(key);
    Target* const target = makefile_.find(name);
    const State s = target != nullptr && target->is_double ? made_double(name, *target, depth) : made(name, target, depth);
    open_.pop_back();
    done_[key] = s;
    return s;
}

std::optional<Maker::Source> Maker::source_for(const std::string& name) {
    const Parts of = parts_of(name);
    if (of.extension.empty()) return std::nullopt;
    for (const std::string& suffix : makefile_.suffixes)
        for (const Rule& r : makefile_.rules) {
            if (!text::iequals(r.from, suffix) || !text::iequals(r.to, of.extension)) continue;
            if (!r.to_folder.empty() && folder_key(r.to_folder) != folder_key(of.folder)) continue;
            std::string folder = !r.from_folder.empty() ? r.from_folder : !r.to_folder.empty() ? std::string() : of.folder;
            if (!folder.empty() && std::string_view("\\/:").find(folder.back()) == std::string_view::npos) folder += '\\';
            std::string source = folder + of.base + suffix;
            if (source.find(' ') != std::string::npos) source = '"' + source + '"';
            if (key_of(source) != key_of(name) && (time_of(source) || makefile_.find(source) != nullptr)) return Source{&r, source};
        }
    return std::nullopt;
}

Maker::State Maker::made(const std::string& name, Target* target, int depth) {
    const std::optional<Time> own = time_of(name);
    TargetMacros macros{target != nullptr ? target->name : name, {}, {}, std::nullopt};
    const std::vector<Command>* commands = nullptr;
    if (target != nullptr) {
        for (const std::string& d : target->blocks.front().dependents)
            for (const std::string& f : files_of(s_.folder, d)) macros.all.push_back(f);
        commands = &target->blocks.front().commands;
    }
    std::optional<Source> source;
    if (commands == nullptr || commands->empty()) {
        source = source_for(name);
        commands = source ? &source->rule->commands : nullptr;
    }
    if (target == nullptr && !source && !own) {
        const std::string why = std::format("don't know how to make '{}'", name);
        if (!on_.goes_on) throw Failure(1073, why);
        warn(4010, std::format("'{}' : build failed; /K specified, continuing ...", name));
        return {std::nullopt, false, true};
    }
    std::vector<std::string> from = macros.all;
    if (source) {
        macros.source = source->name;
        if (std::ranges::none_of(from, [&](const std::string& f) { return key_of(f) == key_of(source->name); })) from.push_back(source->name);
        if (macros.all.empty()) macros.all.push_back(source->name);
    }
    bool has_failed = false;
    std::optional<Time> newest;
    for (const std::string& f : from) {
        const State s = state_of(f, depth + 1);
        has_failed |= s.has_failed;
        if (s.time && (!newest || *s.time > *newest)) newest = s.time;
        if (is_newer(s, own)) macros.newer.push_back(f);
    }
    show_time(name, own, depth);
    if (has_failed) {
        warn(4011, std::format("'{}' : not all dependents available; target not built", name));
        return {own, false, true};
    }
    const bool is_old = !own || !macros.newer.empty() || (on_.all && commands != nullptr);
    const bool has_commands = commands != nullptr && !commands->empty();
    if (!is_old) return {own, false, false};
    if (!has_commands && !(on_.only_touches && !own)) {
        // (nothing is done for it: as new as the newest it depends on)
        if (!own && !newest) return {Time::clock::now(), false, false};
        return {!own || (newest && *newest > *own) ? newest : own, false, false};
    }
    is_something_old_ = true;
    if (on_.only_asks) return {Time::clock::now(), true, false};
    try {
        run(name, has_commands ? *commands : std::vector<Command>{}, macros);
    } catch (const Failure& f) {
        if (!on_.goes_on || f.number != 1077) throw;
        warn(4010, std::format("'{}' : build failed; /K specified, continuing ...", name));
        return {own, false, true};
    }
    return {Time::clock::now(), true, false};
}

Maker::State Maker::made_double(const std::string& name, const Target& target, int depth) {
    const std::optional<Time> own = time_of(name);
    State out{own, false, false};
    TargetMacros macros{target.name, {}, {}, std::nullopt};
    for (const Block& b : target.blocks) {
        macros.newer.clear();
        bool has_failed = false;
        std::size_t count = 0;
        for (const std::string& d : b.dependents)
            for (const std::string& f : files_of(s_.folder, d)) {
                const State s = state_of(f, depth + 1);
                ++count;
                has_failed |= s.has_failed;
                macros.all.push_back(f);
                if (is_newer(s, own)) macros.newer.push_back(f);
            }
        if (b.commands.empty()) continue;       // (its dependents are the next one's too)
        if (has_failed) {
            warn(4011, std::format("'{}' : not all dependents available; target not built", name));
            out.has_failed = true;
        } else if (count == 0 || !own || !macros.newer.empty() || on_.all) {
            is_something_old_ = true;
            if (!on_.only_asks) run(name, b.commands, macros);
            out = {Time::clock::now(), true, out.has_failed};
        }
        macros.all.clear();
    }
    show_time(name, own, depth);
    if (!out.time) out.time = Time::clock::now();
    return out;
}

void Maker::run(const std::string& name, const std::vector<Command>& commands, const TargetMacros& macros) {
    if (on_.only_touches) {
        s_.out(std::format("\ttouch {}\n", name));
        std::error_code error;
        if (!on_.only_shows && time_of(name)) std::filesystem::last_write_time(path_of(s_.folder, name), Time::clock::now(), error);
        return;
    }
    for (const Command& c : commands) {
        // `!` runs the command once for each of the dependents that are in it.
        const std::string_view marks = std::string_view(c.text).substr(0, c.text.find_first_not_of("@-!0123456789 \t"));
        const bool is_all = c.text.find("$**") != std::string::npos || c.text.find("$(**") != std::string::npos;
        const bool is_newer_only = !is_all && (c.text.find("$?") != std::string::npos || c.text.find("$(?") != std::string::npos);
        const bool is_many = marks.find('!') != std::string_view::npos && (is_all || is_newer_only);
        if (!is_many) {
            run_one(c, c.text, macros);
            continue;
        }
        for (const std::string& one : is_all ? macros.all : macros.newer) {
            TargetMacros m = macros;
            (is_all ? m.all : m.newer) = {one};
            run_one(c, c.text, m);
        }
    }
}

std::string Maker::with_files(const Command& command, std::string text, const TargetMacros& macros) {
    for (const InlineFile& f : command.files) {
        const std::size_t at = text.find('\x01');
        if (at == std::string::npos) break;
        std::string name = plain(macros_.expand_in_target(f.name, macros));
        std::filesystem::path path;
        if (name.empty()) {
            const std::string folder = s_.variable("TMP").value_or(s_.variable("TEMP").value_or(""));
            path = path_of(s_.folder, folder) / ("nm" + fs::unique_suffix() + ".tmp");
            name = written(path);
        } else {
            path = path_of(shell_.folder(), name);
        }
        if (!on_.only_shows) fs::write_text(path, macros_.expand_in_target(f.text, macros));
        if (!f.is_kept) to_delete_.emplace_back(path, name);
        text.replace(at, 1, name);
    }
    return text;
}

void Maker::run_one(const Command& command, std::string text, const TargetMacros& macros) {
    text = macros_.expand_in_target(text, macros);
    bool is_silent = on_.is_silent, ignores_all = on_.ignores_errors;
    int ignored = 0;
    std::size_t at = 0;
    for (; at < text.size(); ++at) {
        const char c = text[at];
        if (c == '@') {
            is_silent = true;
        } else if (c == '-') {
            const std::size_t digits = std::min(text.find_first_not_of("0123456789", at + 1), text.size()) - at - 1;
            if (digits == 0) ignores_all = true;
            else ignored = std::stoi(text.substr(at + 1, std::min<std::size_t>(digits, 9)));
            at += digits;
        } else if (c != '!' && std::isspace(static_cast<unsigned char>(c)) == 0) {
            break;
        }
    }
    text = with_file_name(with_files(command, text.substr(at), macros), macros);
    if (text.empty()) return;
    if (!is_silent || on_.only_shows) s_.out("\t" + text + "\n");
    const auto [code, program] = on_.only_shows ? shell_.run_if_state(text).value_or(Shell::Ended{}) : shell_.run(text);
    if (code == 0 || ignores_all || (code > 0 && code <= ignored)) return;
    throw Failure(1077, std::format("'{}' : return code '0x{:x}'", program, static_cast<unsigned>(code)));
}

}  // namespace cb::build::nmake
