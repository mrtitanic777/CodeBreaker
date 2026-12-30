#include "makefile.hpp"

#include <algorithm>
#include <cctype>
#include <format>
#include <optional>
#include <ranges>
#include <string_view>
#include <utility>

#include "core/fs.hpp"
#include "core/text.hpp"
#include "expression.hpp"
#include "failure.hpp"

namespace cb::build::nmake {
namespace {

bool is_space(char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; }
bool is_letter(char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0; }

std::string_view trimmed(std::string_view s) {
    while (!s.empty() && is_space(s.front())) s.remove_prefix(1);
    while (!s.empty() && is_space(s.back())) s.remove_suffix(1);
    return s;
}

std::vector<std::string> lines_of(const std::string& text) {
    std::vector<std::string> out;
    const std::size_t stop = std::min(text.find('\x1a'), text.size());       // (Ctrl+Z ends a text of DOS)
    for (std::size_t at = 0; at < stop;) {
        const std::size_t end = std::min(text.find('\n', at), stop);
        out.push_back(text.substr(at, end - at));
        if (!out.back().empty() && out.back().back() == '\r') out.back().pop_back();
        at = end + 1;
    }
    return out;
}

// Where the first character of `signs` stands that is not in $(...), {...} or quotes.
std::size_t find_outside(std::string_view s, std::string_view signs) {
    int depth = 0;
    bool in_quotes = false;
    for (std::size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (c == '"') in_quotes = !in_quotes;
        else if (c == '^' && i + 1 < s.size()) ++i;
        else if (in_quotes) continue;
        else if (c == '(' || c == '{') ++depth;
        else if ((c == ')' || c == '}') && depth > 0) --depth;
        else if (depth == 0 && signs.find(c) != std::string_view::npos) {
            // (a letter alone in front of ':' is a drive)
            const bool is_drive = c == ':' && i > 0 && is_letter(s[i - 1]) && (i == 1 || is_space(s[i - 2])) && !(i + 1 < s.size() && s[i + 1] == ':');
            if (!is_drive) return i;
        }
    }
    return std::string_view::npos;
}

// The rule that a target such as `{src}.c{out}.obj` stands for.
std::optional<Rule> rule_of(std::string_view name) {
    Rule out;
    const auto part = [&](std::string& folder, std::string& extension) {
        if (name.starts_with("{")) {
            const std::size_t end = name.find('}');
            if (end == std::string_view::npos) return false;
            folder = name.substr(1, end - 1);
            while (folder.size() > 1 && (folder.back() == '\\' || folder.back() == '/')) folder.pop_back();
            if (folder == ".") folder.clear();
            name.remove_prefix(end + 1);
        }
        if (!name.starts_with(".")) return false;
        const std::size_t end = std::min(name.find_first_of(".{", 1), name.size());
        extension = name.substr(0, end);
        name.remove_prefix(end);
        return extension.size() > 1 && extension.find_first_of("\\/ \"") == std::string::npos;
    };
    const bool names_folder = [&] {
        const std::size_t second = name.starts_with("{") ? name.find('}') + 1 : 0;
        return name.find('{', second) != std::string_view::npos;
    }();
    if (!part(out.from_folder, out.from) || !part(out.to_folder, out.to) || !name.empty()) return std::nullopt;
    if (names_folder && out.to_folder.empty()) out.to_folder = ".";
    return out;
}

class Reader {
public:
    explicit Reader(const Reading& reading) : r_(reading) {}

    void read(const std::string& name, const std::string& text) {
        const File file{name, lines_of(text)};
        const std::size_t conditions = conditions_.size();
        files_.push_back(&file);
        const std::size_t before = std::exchange(line_, 0);
        std::size_t said = 0;
        try {
            while (line_ < file.lines.size()) {
                said = line_ + 1;
                one_line();
            }
            said = file.lines.size() + 1;
            if (conditions_.size() > conditions) throw Failure(1020, "end-of-file found before next directive");
        } catch (Failure& f) {
            if (f.place.empty()) f.place = std::format("{}({})", name, said);
            throw;
        }
        line_ = before;
        files_.pop_back();
    }

private:
    struct File {
        std::string name;
        std::vector<std::string> lines;
    };
    struct Condition {
        bool is_read;               // the lines here
        bool was_read = false;      // a part before
        bool may_be_read;           // what is around it is read
        bool has_else = false;
    };

    const std::vector<std::string>& lines() const { return files_.back()->lines; }
    bool is_read() const { return conditions_.empty() || conditions_.back().is_read; }

    // Directives hold between the lines of one statement or command too.
    void directives_between() {
        while (line_ < lines().size() && (lines()[line_].starts_with("!") || !is_read())) {
            if (lines()[line_].starts_with("!")) directive();
            else ++line_;
        }
    }

    // A line that is no command, with the ones it goes on in and without its remark. "^" in front of a character takes away
    // its meaning and is taken away itself; "^^" and "^$" stay as they are, and a directive has all of them.
    std::string statement(bool is_directive = false) {
        std::string out;
        for (bool goes_on = true; goes_on && line_ < lines().size();) {
            goes_on = false;
            if (!out.empty() && !is_directive) directives_between();
            if (line_ >= lines().size()) break;
            std::string_view s = lines()[line_++];
            if (!out.empty())
                while (!s.empty() && is_space(s.front())) s.remove_prefix(1);
            for (std::size_t i = 0; i < s.size(); ++i) {
                const bool is_last = i + 1 == s.size();
                if (s[i] == '#') break;
                if (s[i] == '\\' && is_last) {
                    while (is_directive && !out.empty() && is_space(out.back())) out.pop_back();
                    out += ' ';
                    goes_on = true;
                } else if (s[i] != '^' || is_directive) {
                    out += s[i];
                } else if (is_last) {
                    out += '\n';
                    goes_on = true;
                } else if (s[i + 1] == '^' || s[i + 1] == '$') {
                    out += '^';
                    out += s[++i];
                } else {
                    out += s[++i];
                }
            }
        }
        return out;
    }

    void one_line() {
        const std::string& s = lines()[line_];
        if (s.starts_with("!")) return directive();
        const std::string_view inside = trimmed(s);
        if (!is_read() || inside.empty() || s.starts_with("#")) {
            ++line_;
            return;
        }
        if (is_space(s.front())) {
            if (!has_block_) throw Failure(1033, std::format("syntax error : '{}' unexpected", names_in(inside).front()));
            std::string text(inside);
            ++line_;
            while (text.ends_with("\\") && !text.ends_with("^\\") && line_ < lines().size()) {
                text.pop_back();
                text += ' ';
                directives_between();
                if (line_ < lines().size()) text += trimmed(lines()[line_++]);
            }
            return command(text);
        }
        has_block_ = false;
        const std::string whole = statement();
        const std::size_t sign = find_outside(whole, "=:");
        if (trimmed(whole).empty()) return;
        if (sign == std::string::npos) {
            if (names_in(whole).size() > 1) throw Failure(1034, "syntax error : separator missing");
            throw Failure(1035, "syntax error : expected ':' or '=' separator");
        }
        if (whole[sign] == '=') macro(std::string_view(whole).substr(0, sign), std::string_view(whole).substr(sign + 1));
        else description(whole, sign);
    }

    void macro(std::string_view left, std::string_view right) {
        const std::vector<std::string> names = names_in(r_.macros.expand(left));
        if (names.empty()) throw Failure(1033, "syntax error : '=' unexpected");
        if (names.size() > 1) throw Failure(1036, "syntax error : too many names to left of '='");
        check_name(names[0]);
        r_.macros.set(names[0], std::string(trimmed(right)), Origin::Makefile);
    }
    static void check_name(const std::string& name) {
        for (const char c : name)
            if (std::isalnum(static_cast<unsigned char>(c)) == 0 && c != '_') throw Failure(1001, std::format("syntax error : illegal character '{}' in macro", c));
    }

    void description(const std::string& whole, std::size_t sign) {
        const bool is_double = whole.substr(sign, 2) == "::";
        std::vector<std::string> targets;
        for (const std::string& n : names_in(r_.macros.expand(whole.substr(0, sign))))
            for (const std::string& one : n.starts_with("{") || n.starts_with(".") ? std::vector<std::string>{n} : files_of(r_.folder, n)) targets.push_back(one);
        if (targets.empty()) throw Failure(1033, "syntax error : ':' unexpected");
        const std::string right = whole.substr(sign + (is_double ? 2 : 1));
        const std::size_t semicolon = find_outside(right, ";");
        // ($$@ is a target's name here as $@ is)
        std::string list = right.substr(0, semicolon);
        for (std::size_t at = 0; (at = list.find("$$", at)) != std::string::npos; ++at)
            if (list.compare(at + 2, 1, "@") == 0 || list.compare(at + 2, 2, "(@") == 0) list.erase(at, 1);
        const std::string dependents = r_.macros.expand_all_but_the_targets(list);
        if (find_outside(dependents, ":") != std::string::npos) throw Failure(1033, "syntax error : ':' unexpected");
        open_targets_.clear();
        open_rule_ = drops_ = false;
        if (targets.size() == 1 && dot_word(targets[0], names_in(dependents))) return;
        has_block_ = true;
        const std::optional<Rule> rule = targets.size() == 1 ? rule_of(targets[0]) : std::nullopt;
        if (rule) {
            if (is_double) throw Failure(1088, "invalid separator '::' on inference rule");
            if (!trimmed(dependents).empty()) throw Failure(1086, "inference rule cannot have dependents");
            std::erase_if(r_.into.rules, [&](const Rule& old) { return key(old) == key(*rule); });
            r_.into.rules.insert(r_.into.rules.begin(), *rule);
            open_rule_ = true;
        } else {
            if (r_.into.first.empty()) r_.into.first = targets;
            for (const std::string& name : targets) add_block(name, is_double, dependents);
        }
        if (semicolon != std::string::npos)
            if (const std::string_view first = trimmed(std::string_view(right).substr(semicolon + 1)); !first.empty()) command(std::string(first));
    }
    static std::string key(const Rule& r) { return key_of(r.from_folder) + "|" + text::lower(r.from) + "|" + key_of(r.to_folder) + "|" + text::lower(r.to); }

    // .SUFFIXES and the like.
    bool dot_word(const std::string& name, const std::vector<std::string>& given) {
        Makefile& m = r_.into;
        if (name == ".SUFFIXES") {
            if (given.empty()) m.suffixes.clear();
            for (const std::string& s : given)
                if (std::ranges::find(m.suffixes, s) == m.suffixes.end()) m.suffixes.push_back(s);
        } else if (name == ".IGNORE") {
            m.switches.ignores_errors = true;
        } else if (name == ".SILENT") {
            m.switches.is_silent = true;
        } else if (name == ".PRECIOUS") {
            m.precious.insert(given.begin(), given.end());
        } else {
            return false;
        }
        return true;
    }

    void add_block(const std::string& name, bool is_double, const std::string& dependents) {
        Makefile& m = r_.into;
        const std::string names = r_.macros.expand_in_target(dependents, TargetMacros{name, {}, {}, std::nullopt});
        const auto [at, is_new] = m.by_name.try_emplace(key_of(name), m.targets.size());
        if (is_new) m.targets.push_back({name, is_double, {}});
        Target& t = m.targets[at->second];
        if (t.is_double != is_double) throw Failure(1087, "cannot have : and :: dependents for same target");
        if (t.blocks.empty() || is_double) t.blocks.emplace_back();
        Block& b = t.blocks.back();
        for (const std::string& n : names_in(names)) b.dependents.push_back(n);
        open_targets_.push_back(at->second);
        has_commands_already_ = false;
        for (const std::size_t open : open_targets_) has_commands_already_ |= !m.targets[open].blocks.back().commands.empty();
    }

    void command(const std::string& text) {
        Command c;
        c.text = r_.macros.expand_all_but_the_targets(text);
        for (std::size_t at = 0; (at = c.text.find("<<", at)) != std::string::npos; ++at) {
            std::size_t end = at + 2;
            while (end < c.text.size() && !is_space(c.text[end]) && c.text[end] != '"') ++end;
            InlineFile file;
            file.name = c.text.substr(at + 2, end - at - 2);
            c.text.replace(at, end - at, 1, '\x01');        // (its name comes in there)
            read_inline(file);
            c.files.push_back(std::move(file));
        }
        if (open_rule_) {
            r_.into.rules.front().commands.push_back(std::move(c));
            return;
        }
        if (has_commands_already_) {
            has_commands_already_ = false;
            drops_ = true;
            r_.warn(4004, std::format("too many rules for target '{}'", r_.into.targets[open_targets_.front()].name));
        }
        if (drops_) return;
        for (const std::size_t t : open_targets_) r_.into.targets[t].blocks.back().commands.push_back(c);
    }

    // What stands below a command with <<, to the line that begins with << again.
    void read_inline(InlineFile& file) {
        for (;;) {
            if (line_ >= lines().size()) throw Failure(1033, "syntax error : 'EOF' unexpected", std::format("{}({})", files_.back()->name, line_ + 1));
            if (lines()[line_].starts_with("!")) {
                directive();
                continue;
            }
            const std::string& s = lines()[line_++];
            if (!is_read()) continue;
            if (s.starts_with("<<")) {
                std::string how = text::upper(s.substr(2));
                while (!how.empty() && is_space(how.back())) how.pop_back();
                if (!how.empty() && how != "KEEP" && how != "NOKEEP") throw Failure(1094, "syntax error : only (NO)KEEP allowed here", std::format("{}({})", files_.back()->name, line_ + 1));
                file.is_kept = how == "KEEP";
                file.text = r_.macros.expand_all_but_the_targets(file.text);       // (as one: a macro may go over several lines)
                return;
            }
            file.text += s + "\n";
        }
    }

    void directive() {
        const std::string whole = statement(true);
        std::string_view rest = trimmed(std::string_view(whole).substr(1));
        const auto word = [&] {
            std::size_t end = 0;
            while (end < rest.size() && is_letter(rest[end])) ++end;
            const std::string out = text::upper(std::string(rest.substr(0, end)));
            rest = trimmed(rest.substr(end));
            return out;
        };
        std::string what = word();
        const auto is_if = [](std::string_view w) { return w == "IF" || w == "IFDEF" || w == "IFNDEF"; };
        if (is_if(what)) {
            const bool may = is_read();
            conditions_.push_back({false, false, may, false});
            conditions_.back().is_read = may && holds(what, rest);
        } else if (what.starts_with("ELSE")) {
            what.erase(0, 4);
            if (what.empty()) what = word();
            if (!what.empty() && !is_if(what)) throw Failure(1017, "unknown directive '!ELSE " + what + "'");
            if (conditions_.empty() || conditions_.back().has_else) throw Failure(1021, "syntax error : !ELSE unexpected");
            const Condition before = conditions_.back();
            const bool was_read = before.was_read || before.is_read, may = before.may_be_read && !was_read;
            const bool is_now = may && (what.empty() || holds(what, rest));
            conditions_.back() = {is_now, was_read, before.may_be_read, what.empty()};
        } else if (what == "ENDIF") {
            if (conditions_.empty()) throw Failure(1021, "syntax error : !ELSE unexpected");       // (its words)
            conditions_.pop_back();
        } else if (what != "MESSAGE" && what != "ERROR" && what != "INCLUDE" && what != "CMDSWITCHES" && what != "UNDEF") {
            throw Failure(1017, std::format("unknown directive '!{}'", what));
        } else if (is_read()) {
            act(what, rest);
        }
    }

    bool holds(const std::string& what, std::string_view rest) const {
        const std::string condition = r_.macros.expand(rest);
        if (what == "IF") {
            const Questions questions{[&](const std::string& n) { return r_.macros.is_defined(n); }, [&](const std::string& n) { return exists(n); }, r_.exit_code};
            return is_true(condition, questions);
        }
        const std::vector<std::string> names = names_in(condition);
        if (names.empty()) throw Failure(1018, "directive and/or expression part missing");
        if (names.size() > 1) throw Failure(1033, std::format("syntax error : '{}' unexpected", names[0]));
        return r_.macros.is_defined(names[0]) == (what == "IFDEF");
    }
    bool exists(const std::string& name) const {
        std::error_code error;
        return std::filesystem::exists(path_of(r_.folder, name), error);        // (* and ? mean nothing here)
    }

    void act(const std::string& what, std::string_view rest) {
        if (what == "MESSAGE") return r_.say(r_.macros.expand(rest));
        if (what == "ERROR") throw Failure(1050, r_.macros.expand(rest));
        if (what == "INCLUDE") return include(r_.macros.expand(rest));
        const std::vector<std::string> words = names_in(r_.macros.expand(rest));
        if (what == "UNDEF") {
            for (const std::string& n : words) r_.macros.remove(n);
            return;
        }
        for (const std::string& w : words) {
            const bool is_on = w[0] == '+';
            for (const char c : std::string_view(w).substr(is_on || w[0] == '-' ? 1 : 0)) {
                bool* const one = std::string_view("DINS").find(static_cast<char>(std::toupper(static_cast<unsigned char>(c)))) == std::string_view::npos ? nullptr : r_.into.switches.of(c);
                if (one == nullptr) throw Failure(1024, "illegal argument to !CMDSWITCHES");
                *one = is_on;
            }
        }
        r_.macros.set("MAKEFLAGS", r_.into.switches.letters(), Origin::CommandLine);
    }

    void include(const std::string& given) {
        std::string name(trimmed(given));
        const bool is_of_system = name.size() > 1 && name.front() == '<' && name.back() == '>';
        if (is_of_system) name = name.substr(1, name.size() - 2);
        else name = plain(name);
        if (trimmed(given).empty()) throw Failure(1031, "filename missing (or macro is null)");
        std::vector<std::filesystem::path> folders;
        const bool has_folder = name.find_first_of("\\/:") != std::string::npos;
        if (!is_of_system || has_folder) folders.push_back({});
        if (!has_folder) {
            if (!is_of_system)
                for (const File* const f : files_ | std::views::reverse) folders.push_back(fs::from_text(f->name).parent_path());
            for (std::size_t at = 0; at < r_.include.size();) {
                const std::size_t end = std::min(r_.include.find(';', at), r_.include.size());
                if (end > at) folders.push_back(fs::from_text(r_.include.substr(at, end - at)));
                at = end + 1;
            }
            if (is_of_system) folders.push_back({});
        }
        for (const std::filesystem::path& folder : folders) {
            const std::filesystem::path path = path_of(folder, name);
            std::error_code error;
            if (!std::filesystem::is_regular_file(r_.folder / path, error)) continue;
            return read(written(path), fs::read_text(r_.folder / path));
        }
        throw Failure(1052, std::format("file '{}' not found", name));
    }

    const Reading& r_;
    std::vector<const File*> files_;
    std::size_t line_ = 0;                      // the next one of the file that is read
    std::vector<Condition> conditions_;
    std::vector<std::size_t> open_targets_;     // the commands that follow are theirs
    bool open_rule_ = false;                    // or the first rule's
    bool has_block_ = false, has_commands_already_ = false, drops_ = false;
};

// Whether `name` fits `pattern`, * and ? in it.
bool fits(std::string_view pattern, std::string_view name) {
    if (pattern.empty()) return name.empty();
    if (pattern[0] == '*') return fits(pattern.substr(1), name) || (!name.empty() && fits(pattern, name.substr(1)));
    return !name.empty() && (pattern[0] == '?' || pattern[0] == name[0]) && fits(pattern.substr(1), name.substr(1));
}

}  // namespace

bool* Switches::of(char letter) {
    switch (std::toupper(static_cast<unsigned char>(letter))) {
    case 'A': return &all;
    case 'B': return &equal_too;
    case 'C': return &no_messages;
    case 'D': return &shows_times;
    case 'E': return &environment_first;
    case 'I': return &ignores_errors;
    case 'K': return &goes_on;
    case 'L': return &no_logo;
    case 'N': return &only_shows;
    case 'P': return &prints;
    case 'Q': return &only_asks;
    case 'R': return &no_rules;
    case 'S': return &is_silent;
    case 'T': return &only_touches;
    default: return nullptr;
    }
}

std::string Switches::letters() const {
    std::string out;
    Switches copy = *this;
    for (const char c : std::string_view("LPSAENDBCIKQRT"))
        if (*copy.of(c)) out += c;
    return out;
}

Target* Makefile::find(const std::string& name) {
    const auto it = by_name.find(key_of(name));
    return it == by_name.end() ? nullptr : &targets[it->second];
}

std::string plain(const std::string& name) { return name.size() > 1 && name.front() == '"' && name.back() == '"' ? name.substr(1, name.size() - 2) : name; }

std::string key_of(const std::string& name) {
    std::string out;
    for (const char c : plain(name)) {
        const char one = c == '\\' ? '/' : c;
        if (one == '/' && out.size() > 1 && out.back() == '/') continue;
        out += one;
    }
    while (out.starts_with("./") && out.size() > 2) out.erase(0, 2);
    static const bool are_one = fs::same_path("A", "a");
    return are_one ? text::lower(out) : out;
}

std::string written(const std::filesystem::path& path) {
    std::string out = fs::to_text(path);
    if constexpr (std::filesystem::path::preferred_separator == '\\') std::ranges::replace(out, '/', '\\');
    return out;
}

std::filesystem::path path_of(const std::filesystem::path& folder, const std::string& name) {
    std::string file = plain(name);
    std::ranges::replace(file, '\\', '/');
    return folder / fs::from_text(file);
}

std::vector<std::string> files_of(const std::filesystem::path& folder, const std::string& name) {
    std::error_code error;
    const std::string file = plain(name);
    const auto quoted = [&](const std::string& n) { return n.find(' ') == std::string::npos ? n : '"' + n + '"'; };
    if (file.starts_with("{")) {
        const std::size_t end = file.find('}');
        if (end == std::string::npos) return {name};
        const std::string rest = file.substr(end + 1);
        if (std::filesystem::exists(path_of(folder, rest), error)) return {quoted(rest)};
        for (std::size_t at = 1; at < end;) {
            const std::size_t stop = std::min(file.find(';', at), end);
            std::string in = file.substr(at, stop - at);
            at = stop + 1;
            if (in.empty()) continue;
            if (in.back() != '\\' && in.back() != '/') in += '\\';
            std::string there = in + rest;
            if (std::filesystem::exists(path_of(folder, there), error)) return {quoted(there)};
        }
        return {quoted(rest)};
    }
    if (file.find_first_of("*?") == std::string::npos) return {name};
    const std::size_t slash = file.find_last_of("\\/:");
    const std::string in = slash == std::string::npos ? "" : file.substr(0, slash + 1), pattern = text::lower(file.substr(in.size()));
    std::vector<std::string> out;
    for (std::filesystem::directory_iterator it(in.empty() ? folder : path_of(folder, in), error), end; !error && it != end; it.increment(error)) {
        const std::string one = fs::to_text(it->path().filename());
        if (fits(pattern, text::lower(one)) || (pattern.ends_with(".*") && fits(pattern.substr(0, pattern.size() - 2), text::lower(one)))) out.push_back(quoted(in + one));
    }
    std::ranges::sort(out, {}, [](const std::string& s) { return text::lower(s); });
    return out.empty() ? std::vector{name} : out;
}

void read_makefile(const Reading& reading, const std::string& name, const std::string& text) { Reader(reading).read(name, text); }

void add_predefined_rules(const Reading& reading) {
    static constexpr std::pair<const char*, const char*> kPrograms[] = {{"AS", "ml"}, {"BC", "bc"}, {"CC", "cl"}, {"COBOL", "cobol"}, {"CPP", "cl"}, {"CXX", "cl"}, {"FOR", "fl"}, {"PASCAL", "pl"}, {"RC", "rc"}};
    for (const auto& [name, program] : kPrograms) reading.macros.set(name, program, Origin::Predefined);
    reading.into.suffixes = {".exe", ".obj", ".asm", ".c", ".cpp", ".cxx", ".bas", ".cbl", ".for", ".pas", ".res", ".rc"};
    // (macros in them are worked out when they are used, so that the makefile's CFLAGS holds: see Maker::rule_for)
    static constexpr struct { const char *from, *to, *command; } kRules[] = {
        {".asm", ".exe", "$(AS) $(AFLAGS) $*.asm"}, {".asm", ".obj", "$(AS) $(AFLAGS) /c $*.asm"}, {".c", ".exe", "$(CC) $(CFLAGS) $*.c"}, {".c", ".obj", "$(CC) $(CFLAGS) /c $*.c"},
        {".cpp", ".exe", "$(CPP) $(CPPFLAGS) $*.cpp"}, {".cpp", ".obj", "$(CPP) $(CPPFLAGS) /c $*.cpp"}, {".cxx", ".exe", "$(CXX) $(CXXFLAGS) $*.cxx"}, {".cxx", ".obj", "$(CXX) $(CXXFLAGS) /c $*.cxx"},
        {".bas", ".obj", "$(BC) $(BFLAGS) $*.bas;"}, {".cbl", ".exe", "$(COBOL) $(COBFLAGS) $*.cbl, $*.exe;"}, {".cbl", ".obj", "$(COBOL) $(COBFLAGS) $*.cbl;"},
        {".for", ".exe", "$(FOR) $(FFLAGS) $*.for"}, {".for", ".obj", "$(FOR) /c $(FFLAGS) $*.for"}, {".pas", ".exe", "$(PASCAL) $(PFLAGS) $*.pas"}, {".pas", ".obj", "$(PASCAL) /c $(PFLAGS) $*.pas"},
        {".rc", ".res", "$(RC) $(RFLAGS) /r $*"},
    };
    for (const auto& r : kRules) reading.into.rules.push_back({"", r.from, "", r.to, {Command{r.command, {}}}});
}

}  // namespace cb::build::nmake
