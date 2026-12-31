#include <algorithm>
#include <array>
#include <cctype>
#include <optional>
#include <utility>

#include "build/own_tools.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/text.hpp"
#include "maker.hpp"

namespace cb::build::nmake {
namespace {

using own_tools::Tool;
struct Own {
    std::string_view name;
    Tool tool;
};
constexpr std::array kOwn{Own{"cl", Tool::Compiler}, Own{"link", Tool::Linker}, Own{"lib", Tool::Librarian}, Own{"implib", Tool::ImportLibrarian}, Own{"ml", Tool::Assembler}, Own{"rc", Tool::ResourceCompiler}};

struct Words {
    std::vector<std::string> words;
    std::string file;               // > or >>
    bool is_appended = false, are_both = false;     // both: 2>&1
};

// The command's words as a C program gets them, and where its text goes. Nothing: it needs the shell (|, &, <, 2>file).
std::optional<Words> split(const std::string& command) {
    Words out;
    std::string one;
    bool in_quotes = false, has_one = false;
    const auto end_word = [&] {
        if (has_one) out.words.push_back(std::exchange(one, {}));
        has_one = false;
    };
    for (std::size_t i = 0; i < command.size(); ++i) {
        const char c = command[i];
        if (c == '\\') {
            // (backslashes count two for one in front of a quote only)
            std::size_t n = 1;
            while (i + n < command.size() && command[i + n] == '\\') ++n;
            const bool is_before_quote = i + n < command.size() && command[i + n] == '"';
            one.append(is_before_quote ? n / 2 : n, '\\');
            has_one = true;
            i += n - 1;
            if (is_before_quote && n % 2 == 1) {
                one += '"';
                ++i;
            }
        } else if (c == '"') {
            in_quotes = !in_quotes;
            has_one = true;
        } else if (in_quotes) {
            one += c;
        } else if (std::isspace(static_cast<unsigned char>(c)) != 0) {
            end_word();
        } else if (command.compare(i, 4, "2>&1") == 0 && !has_one) {
            out.are_both = true;
            i += 3;
        } else if (c == '>') {
            if (one == "2" || !out.file.empty()) return std::nullopt;
            if (one == "1") {
                one.clear();
                has_one = false;
            }
            end_word();
            out.is_appended = i + 1 < command.size() && command[i + 1] == '>';
            i += out.is_appended ? 2 : 1;
            while (i < command.size() && command[i] == ' ') ++i;
            const bool has_quotes = i < command.size() && command[i] == '"';
            for (i += has_quotes ? 1 : 0; i < command.size() && (has_quotes ? command[i] != '"' : command[i] != ' '); ++i) out.file += command[i];
            if (out.file.empty()) return std::nullopt;
        } else if (c == '|' || c == '&' || c == '<' || c == '^' || c == '%') {
            return std::nullopt;
        } else {
            one += c;
            has_one = true;
        }
    }
    end_word();
    return out;
}

// The program a word names, when it stands there without a folder.
std::string bare_name(const std::string& word) {
    std::string name = text::lower(word);
    if (name.ends_with(".exe")) name.resize(name.size() - 4);
    return name;
}

// One blank for several where they part words: NMAKE gives a command to the shell word by word.
std::string word_by_word(const std::string& command) {
    std::string out;
    bool in_quotes = false;
    for (const char c : command) {
        const bool is_blank = !in_quotes && std::isspace(static_cast<unsigned char>(c)) != 0;
        if (c == '"') in_quotes = !in_quotes;
        if (!is_blank) out += c;
        else if (!out.empty() && out.back() != ' ') out += ' ';
    }
    if (!in_quotes && out.ends_with(' ')) out.pop_back();
    return out;
}

std::string text_of(const Bytes& bytes) { return std::string(bytes.begin(), bytes.end()); }

}  // namespace

std::optional<std::string> Shell::variable(std::string_view name) const {
    const std::map<std::string, std::string> all = changed();
    if (const auto it = all.find(text::upper(name)); it != all.end()) return it->second;
    return s_.variable(name);
}

std::map<std::string, std::string> Shell::changed() const {
    std::map<std::string, std::string> out = macros_.changed_variables();
    for (const auto& [name, value] : set_) out[name] = value;
    out["MAKEFLAGS"] = switches_.letters();
    return out;
}

std::optional<Shell::Ended> Shell::run_if_state(const std::string& command) {
    std::vector<std::string> words = names_in(command);
    if (words.size() < 2 || !text::iequals(words[0], "set") || command.find('>') != std::string::npos) {       // (`set` takes the whole line, whatever is in it)
        const auto parts = split(command);
        if (!parts || parts->words.empty() || !parts->file.empty()) return std::nullopt;
        words = parts->words;
    }
    const auto code = change_of_state(words, command);
    return code ? std::optional(Ended{*code, words[0]}) : std::nullopt;
}

Shell::Ended Shell::run(const std::string& command) {
    if (auto done = run_if_state(command)) return *std::move(done);
    if (const auto parts = split(command); parts && !parts->words.empty())
        if (const auto code = own_tool(command)) return {*code, parts->words[0]};
    return {program(command), variable("COMSPEC").value_or("sh")};
}

std::optional<int> Shell::change_of_state(const std::vector<std::string>& words, const std::string& command) {
    const std::string first = text::lower(words[0]);
    std::error_code error;
    const auto go = [&](const std::filesystem::path& to) -> std::optional<int> {
        if (!std::filesystem::is_directory(to, error)) return 1;
        folder_ = to.lexically_normal();
        return 0;
    };
    if ((first == "cd" || first == "chdir") && words.size() > 1) {
        const std::size_t at = text::lower(words[1]) == "/d" ? 2 : 1;
        if (words.size() == at + 1) return go(path_of(folder_, words[at]));
    }
    if (first == "cd.." && words.size() == 1) return go(folder_ / "..");
    if (words.size() == 1 && first.size() == 2 && first[1] == ':') return go(fs::from_text(text::upper(first) + "/"));
    if (first == "set" && words.size() > 1) {
        std::size_t at = 3;
        while (at < command.size() && std::isspace(static_cast<unsigned char>(command[at])) != 0) ++at;
        const std::string what = command.substr(at);
        const std::size_t equals = what.find('=');
        if (equals == std::string::npos || equals == 0 || what[0] == '/') return std::nullopt;
        set_[text::upper(what.substr(0, equals))] = what.substr(equals + 1);
        return 0;
    }
    return std::nullopt;
}

std::optional<int> Shell::own_tool(const std::string& command) {
    const auto words = split(command);
    const std::string name = bare_name(words->words[0]);
    const auto own = std::ranges::find(kOwn, name, &Own::name);
    if (own == kOwn.end() && name != "nmake" && name != "bscmake") return std::nullopt;
    const std::vector<std::string> arguments(words->words.begin() + 1, words->words.end());
    ToolOutcome result;
    const bool is_shown = words->file.empty();
    if (name == "nmake") {
        Surroundings inner = s_;
        inner.folder = folder_;
        inner.variable = [this](std::string_view n) { return variable(n); };
        if (!is_shown) {
            inner.shows_at_once = false;
            inner.out = [&](std::string_view t) { result.out += t; };
            if (words->are_both) inner.err = inner.out;
        }
        result.exit_code = nmake::run(arguments, inner);
    } else if (name == "bscmake") {
        result.out = "BSCMAKE: no browser file is made, CodeBreaker has none\n";
    } else {
        own_tools::Call call = own_tools::call_of(arguments);
        if (!call.has_target) call.target = s_.target;
        std::map<std::string, std::string> variables;
        for (const char* const n : {"CL", "LINK", "ML", "INCLUDE", "LIB"})
            if (auto value = variable(n)) variables[n] = std::move(*value);
        result = own_tools::run(own->tool, call.target, call.arguments, folder_, variables);
    }
    if (words->are_both) result.out += std::exchange(result.err, {});
    if (!result.err.empty()) s_.err(result.err);
    if (is_shown) {
        if (!result.out.empty()) s_.out(result.out);
    } else if (const std::filesystem::path file = path_of(folder_, words->file); words->is_appended) {
        fs::append_file(file, to_bytes(result.out));
    } else {
        fs::write_file(file, to_bytes(result.out));
    }
    return result.exit_code;
}

int Shell::program(const std::string& command) const {
    process::ProcessSpec spec;
    if (const auto shell = variable("COMSPEC")) {
        spec.argv = {*shell, "/d", "/s", "/c"};
        spec.as_written = '"' + word_by_word(command) + '"';
    } else {
        spec.argv = {"sh", "-c"};
        spec.as_written = command;
    }
    spec.cwd = folder_;
    spec.env = changed();
    if (s_.shows_at_once) {
        spec.out = process::Capture::Inherit;
        spec.err = process::Capture::Inherit;
        spec.terminal = true;
    }
    const process::ProcessResult result = process::run(spec);
    if (!result.out.empty()) s_.out(text_of(result.out));
    if (!result.err.empty()) s_.err(text_of(result.err));
    return static_cast<int>(result.exit_code);
}

}  // namespace cb::build::nmake
