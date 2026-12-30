#include "macros.hpp"

#include <algorithm>
#include <cctype>
#include <format>

#include "failure.hpp"

namespace cb::build::nmake {
namespace {

bool is_name_letter(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; }

// `from` replaced by `to` everywhere.
std::string replaced(std::string text, std::string_view from, std::string_view to) {
    if (from.empty()) return text;
    for (std::size_t at = 0; (at = text.find(from, at)) != std::string::npos; at += to.size()) text.replace(at, from.size(), to);
    return text;
}

// In $(NAME:from=to) "^" takes away the meaning of what follows it, a line's end and ")" too.
std::string without_carets(std::string_view text) {
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '^' && i + 1 < text.size() && text[i + 1] != '$') ++i;
        out += text[i];
    }
    return out;
}

std::string joined(const std::vector<std::string>& words) {
    std::string out;
    for (const std::string& w : words) out += (out.empty() ? "" : " ") + w;
    return out;
}

// The part of a file name that F, D, B or R asks for; quotes stay around it.
std::string part_of(const std::string& written, char part) {
    const bool has_quotes = written.size() > 1 && written.front() == '"' && written.back() == '"';
    const std::string name = has_quotes ? written.substr(1, written.size() - 2) : written;
    const std::size_t folder_end = name.find_last_of("\\/:");
    const std::size_t file = folder_end == std::string::npos ? 0 : folder_end + 1;
    std::size_t dot = name.rfind('.');
    if (dot == std::string::npos || dot < file) dot = name.size();
    std::string out;
    if (part == 'F') out = name.substr(file);
    else if (part == 'B') out = name.substr(file, dot - file);
    else if (part == 'R') out = name.substr(0, dot);
    else if (file == 0) out = ".";
    else out = name.substr(0, name[folder_end] == ':' || folder_end == 0 || name[folder_end - 1] == ':' ? file : folder_end);
    return has_quotes ? '"' + out + '"' : out;
}

// So long is the name of a target's macro at the start of `text`: @ ** * ? <; 0 when it is none.
std::size_t targets_name(std::string_view text) {
    if (text.starts_with("**")) return 2;
    return !text.empty() && (text[0] == '@' || text[0] == '*' || text[0] == '?' || text[0] == '<') ? 1 : 0;
}

}  // namespace

std::vector<std::string> names_in(std::string_view text) {
    std::vector<std::string> out;
    std::string one;
    bool in_quotes = false;
    for (const char c : text) {
        if (c == '"') in_quotes = !in_quotes;
        if (!in_quotes && std::isspace(static_cast<unsigned char>(c)) != 0) {
            if (!one.empty()) out.push_back(std::move(one));
            one.clear();
        } else {
            one += c;
        }
    }
    if (!one.empty()) out.push_back(std::move(one));
    return out;
}

const Macros::Macro* Macros::find(const std::string& name) const {
    if (const auto it = macros_.find(name); it != macros_.end() && it->second.origin != Origin::Predefined) return it->second.is_removed ? nullptr : &it->second;
    // A variable of the environment: its name is in capitals, whatever the system calls it. A "$" in it begins a macro.
    if (std::ranges::none_of(name, [](unsigned char c) { return std::islower(c) != 0; }))
        if (const auto value = variable_(name)) return &(macros_[name] = {*value, environment_first_ ? Origin::EnvironmentFirst : Origin::Environment});
    const auto it = macros_.find(name);
    return it == macros_.end() ? nullptr : &it->second;
}

bool Macros::leads_to(const std::string& value, const std::string& name, std::vector<std::string>& seen) const {
    for (std::size_t at = 0; (at = value.find('$', at)) != std::string::npos; ++at) {
        if (at > 0 && value[at - 1] == '^') continue;
        if (value.compare(at, 2, "$$") == 0) {
            ++at;
            continue;
        }
        const bool has_bracket = value.compare(at, 2, "$(") == 0;
        const std::size_t from = at + (has_bracket ? 2 : 1), to = has_bracket ? std::min(value.find_first_of(":)", from), value.size()) : std::min(from + 1, value.size());
        const std::string one = value.substr(from, to - from);
        if (one == name) return true;
        if (std::ranges::find(seen, one) != seen.end()) continue;
        seen.push_back(one);
        if (const auto it = macros_.find(one); it != macros_.end() && leads_to(it->second.value, name, seen)) return true;
    }
    return false;
}

void Macros::set(const std::string& name, std::string value, Origin origin) {
    const Macro* const before = find(name);
    if (before != nullptr && before->origin > origin) return;
    const bool is_variable = before != nullptr && (before->origin == Origin::Environment || before->origin == Origin::EnvironmentFirst || changed_.contains(name));
    // $(NAME) in its own new value is what it was until now.
    const std::string itself = "$(" + name;
    for (std::size_t at = 0; (at = value.find('$', at)) != std::string::npos;) {
        if (value.compare(at, itself.size() + 1, itself + ":") == 0) {
            value = replaced(expand(value), "$", "$$");
            break;
        }
        if (value.compare(at, itself.size() + 1, itself + ")") == 0) {
            const std::string old = before != nullptr ? before->value : std::string();
            value.replace(at, itself.size() + 1, old);
            at += old.size();
        } else {
            at += value.compare(at, 2, "$$") == 0 ? 2 : 1;
        }
    }
    if (std::vector<std::string> seen; leads_to(value, name, seen)) throw Failure(1070, std::format("cycle in macro definition '{}'", name));
    macros_[name] = {std::move(value), origin};
    if (is_variable) changed_[name] = expand("$(" + name + ")");
}

void Macros::remove(const std::string& name) {
    if (const Macro* const m = find(name); m != nullptr && m->origin != Origin::CommandLine) macros_[name] = {std::string(), Origin::Makefile, true};
}

std::vector<std::pair<std::string, std::string>> Macros::all() const {
    std::vector<std::pair<std::string, std::string>> out;
    for (const auto& [name, macro] : macros_)
        if (!macro.is_removed) out.emplace_back(name, macro.value);
    return out;
}

std::string Macros::value_of(const std::string& name, Mode mode) const {
    const Macro* const m = find(name);
    if (m == nullptr) return {};
    if (std::ranges::find(open_, name) != open_.end()) throw Failure(1070, std::format("cycle in macro definition '{}'", name));
    open_.push_back(name);
    std::string out;
    try {
        out = expand(m->value, mode, nullptr);
    } catch (...) {
        open_.pop_back();
        throw;
    }
    open_.pop_back();
    return out;
}

std::optional<std::string> Macros::of_target(std::string_view name, const TargetMacros& of) {
    const std::size_t length = targets_name(name);
    const std::string_view base = name.substr(0, length);
    const char part = name.size() > length ? name[length] : '\0';
    std::vector<std::string> words;
    if (base == "@") words = {of.target};
    else if (base == "*") words = {part_of(of.target, 'R')};
    else if (base == "**") words = of.all;
    else if (base == "?") words = of.newer;
    else if (of.source) words = {*of.source};
    else return std::nullopt;
    if (part != '\0')
        for (std::string& w : words) w = part_of(w, part);
    return joined(words);
}

std::string Macros::expand(std::string_view text, Mode mode, const TargetMacros* of) const {
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '^' && i + 1 < text.size() && text[i + 1] == '$') {
            out += "^$";        // (the shell takes the "^" away)
            ++i;
            continue;
        }
        if (c != '$') {
            out += c;
            continue;
        }
        if (++i >= text.size()) break;
        if (text[i] == '$') {
            out += mode == Mode::Command ? "$$" : "$";
            continue;
        }
        std::string_view inside;            // the name, and what follows ':'
        const std::size_t start = i - 1;
        if (text[i] == '(') {
            int depth = 1;
            std::size_t end = i + 1;
            for (; end < text.size() && depth != 0; ++end) {
                if (text[end] == '^' && end + 1 < text.size() && text[end + 1] != '$') ++end;
                else if (text[end] == '(') ++depth;
                else if (text[end] == ')') --depth;
            }
            if (depth != 0) throw Failure(1000, "syntax error : ')' missing in macro invocation");
            inside = text.substr(i + 1, end - i - 2);
            i = end - 1;
        } else {
            const std::size_t length = std::max<std::size_t>(targets_name(text.substr(i)), 1);
            inside = text.substr(i, length);
            i += length - 1;
        }
        const std::string_view whole = text.substr(start, i + 1 - start);
        const std::size_t of_name = targets_name(inside);
        std::size_t colon = inside.find(':');
        if (colon == std::string_view::npos) colon = inside.size();
        const std::string name(inside.substr(0, colon));
        std::string value;
        if (of_name != 0) {
            const bool is_right = name.size() == of_name || (name.size() == of_name + 1 && std::string_view("FDBR").find(name.back()) != std::string_view::npos);
            if (!is_right) throw Failure(1002, "syntax error : invalid macro invocation '$'");
            if (mode == Mode::Command) {
                out += whole;
                continue;
            }
            const std::optional<std::string> found = of != nullptr ? of_target(name, *of) : std::nullopt;
            if (!found && means_nothing) means_nothing(std::string(whole));
            value = found.value_or("");
        } else {
            if (name.empty()) throw Failure(1004, "syntax error : macro name missing");
            if (const auto bad = std::ranges::find_if_not(name, is_name_letter); bad != name.end()) throw Failure(1001, std::format("syntax error : illegal character '{}' in macro", *bad));
            value = value_of(name, mode);
        }
        if (colon < inside.size()) {
            const std::string_view change = inside.substr(colon + 1);
            const std::size_t equals = change.find('=');
            if (equals == std::string_view::npos) throw Failure(1003, "syntax error : '=' missing in macro");
            if (equals == 0) throw Failure(1005, "syntax error : text must follow ':' in macro");
            value = replaced(std::move(value), expand(without_carets(change.substr(0, equals)), mode, of), expand(without_carets(change.substr(equals + 1)), mode, of));
        }
        out += value;
    }
    return out;
}

}  // namespace cb::build::nmake
