#include "build/front/command_line.hpp"

#include <algorithm>
#include <cctype>
#include <initializer_list>
#include <string_view>

namespace cb::build::front {
namespace {

std::string lower(std::string_view s) {
    std::string out(s);
    std::ranges::transform(out, out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

std::string_view extension(std::string_view path) {
    const std::size_t dot = path.find_last_of('.');
    const std::size_t folder = path.find_last_of("/\\:");
    return dot == std::string_view::npos || (folder != std::string_view::npos && dot < folder) ? std::string_view() : path.substr(dot);
}

std::string base_name(std::string_view path) {
    path.remove_prefix(std::min(path.find_last_of("/\\:") + 1, path.size()));
    return std::string(path.substr(0, path.size() - extension(path).size()));
}

// The words of a response file: "..." is one, and \" is a mark in it.
std::vector<std::string> words_of(std::string_view text) {
    std::vector<std::string> out;
    std::string word;
    bool has_word = false, is_quoted = false;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '\\' && i + 1 < text.size() && text[i + 1] == '"') {
            word += '"';
            has_word = true;
            ++i;
        } else if (c == '"') {
            is_quoted = !is_quoted;
            has_word = true;
        } else if (!is_quoted && std::isspace(static_cast<unsigned char>(c)) != 0) {
            if (has_word) out.push_back(std::exchange(word, {}));
            has_word = false;
        } else {
            word += c;
            has_word = true;
        }
    }
    if (has_word) out.push_back(word);
    return out;
}

// A switch that would change the code, and is not known here: it is refused.
bool is_beyond(std::string_view o, bool is_16) {
    const auto starts = [&](std::initializer_list<std::string_view> all) { return std::ranges::any_of(all, [&](std::string_view s) { return o.starts_with(s); }); };
    const auto has = [&](char c) { return o.find(c) != std::string_view::npos; };
    if (starts({"Gh", "GT", "GZ"})) return true;                                // (a call of _penter, thread variables of fibers, checks while it runs)
    if (starts({"Zr", "Zc", "Zg", "Mq"})) return true;                          // (checked pointers, _pascal names of any case, prototypes alone, QuickWin)
    if (starts({"ND", "NM", "NQ", "NV", "vm", "vd"})) return o != "vmb" && o != "vd1";      // (names of segments; how a pointer to a member is made)
    if (o.starts_with('H') && o.size() > 1 && o[1] >= '0' && o[1] <= '9') return true;      // (names cut off)
    if (o.starts_with("QI")) return !o.ends_with('-');                          // (checks for the first Pentiums)
    if (is_16 && o.starts_with('O') && has('q')) return true;            // (p-code)
    if (is_16 && o.starts_with('A')) return has('h') && (has('s') || !has('l'));    // (near code and huge data)
    return false;
}

class Reading {
public:
    Reading(CommandLine& out, Machine machine) : out_(out), machine_(machine) {}

    void run(const std::vector<std::string>& words) {
        for (std::size_t i = 0; i < words.size(); ++i) {
            const std::string_view w = words[i];
            if (w.empty()) continue;
            if (w[0] != '/' && w[0] != '-') {
                file(w);
                continue;
            }
            const std::string_view option = w.substr(1);
            if (option == "link") {
                out_.linker_arguments.assign(words.begin() + static_cast<std::ptrdiff_t>(i) + 1, words.end());
                break;
            }
            // Those whose text may be the next word.
            const auto text = [&](std::size_t skip) {
                if (option.size() > skip || i + 1 == words.size()) return std::string(option.substr(skip));
                return words[++i];
            };
            if (option.starts_with("FI")) out_.forced_includes.push_back(text(2));
            else if (option.starts_with("I")) out_.include_folders.push_back(text(1));
            else if (option.starts_with("D")) out_.definitions.push_back(definition(text(1)));
            else if (option.starts_with("U")) out_.definitions.push_back("!" + text(1));
            else if (option.starts_with("Tc") || option.starts_with("Tp")) out_.sources.push_back({text(2), option[1] == 'c' ? Language::C : Language::Cpp});
            else if (option.starts_with("NT")) out_.module.code_segment = text(2);
            else if (option.starts_with("NC") && machine_ == Machine::Bits16) out_.module.code_class = text(2);
            else if (option == "NF" && machine_ == Machine::Bits32) in_omf_ = true;
            else one(option);
        }
        finish();
    }

private:
    // /DNAME is NAME=1; # may stand for =
    static std::string definition(std::string d) {
        const std::size_t at = d.find_first_of("=#");
        if (at == std::string::npos) return d + "=1";
        d[at] = '=';
        return d;
    }

    void file(std::string_view w) {
        const std::string e = lower(extension(w));
        if (e == ".obj" || e == ".lib" || e == ".def" || e == ".res") {
            out_.linker_arguments.emplace_back(w);
            return;
        }
        out_.sources.push_back({std::string(w), e == ".cpp" || e == ".cxx" || e == ".cc" ? Language::Cpp : Language::C});
    }

    void one(std::string_view o) {
        if (is_beyond(o, machine_ == Machine::Bits16)) {
            out_.said.push_back("Command line error D2021 : not compiled: the switch '/" + std::string(o) + "'");
            return;
        }
        if (o == "vmb" || o == "vd1") return;       // (what is done without them)
        switch (o[0]) {
        case 'A': case 'G': case 'O': case 'J': code_ += " /" + std::string(o); return;
        case 'E': case 'P':
            out_.action = o == "P" ? CommandLine::Action::PreprocessToFile : CommandLine::Action::Preprocess;
            if (o == "EP") out_.with_lines = false;
            return;
        case 'C': case 'c': return;                                 // (comments left in; only compiled, which is all this does)
        case 'F':
            if (o.starts_with("Fo")) out_.object = o.substr(2);
            else if (o.starts_with("Fi")) out_.preprocessed = o.substr(2);
            else if (o.starts_with("FP")) code_ += " /" + std::string(o);
            return;                                                 // (/Fe, /Fm: the linker's; /Fa, /Fc, /Fd, /Fp, /Fr: files that are not made)
        case 'M':
            if (o.starts_with("MT")) library_ = "LIBCMT";
            if (o.starts_with("MD")) library_ = "MSVCRT";
            if (o.starts_with("ML")) library_ = "LIBC";
            if (o.starts_with("MT") || o.starts_with("MD")) out_.definitions.insert(out_.definitions.begin(), "_MT=1");
            if (o.starts_with("MD")) out_.definitions.insert(out_.definitions.begin(), "_DLL=1");
            if (o.ends_with('d')) library_ += "D";
            return;
        case 'T':
            if (o == "TC" || o == "TP") all_ = o[1] == 'C' ? Language::C : Language::Cpp;
            return;
        case 'W': case 'w':
            if (o == "w") out_.warning_level = 0;
            else if (o == "WX") out_.warnings_are_errors = true;
            else if (o.size() == 2 && o[1] >= '0' && o[1] <= '4') out_.warning_level = o[1] - '0';
            else break;
            return;
        case 'X': out_.no_standard_folders = true; return;
        case 'Y': case 'V': case 'H': case 'n': case 'b': case 'i': case 'f': case 'q': case 'S': case 'R': case 'Q': return;   // (precompiled headers, versions, listings and so on)
        case 'Z':
            if (o == "Zs") out_.action = CommandLine::Action::CheckOnly;
            else if (o == "Zl") no_libraries_ = true;
            else if (o == "Zd" || o == "Zi" || o == "Z7") {
                out_.line_numbers = true;
                if (o != "Zd") out_.symbols = true;
            }
            else code_ += " /" + std::string(o);
            return;
        default: break;
        }
        out_.said.push_back("Command line warning D4002 : ignoring unknown option '/" + std::string(o) + "'");
    }

    void finish() {
        out_.target = Target::of_switches(code_, machine_);
        out_.target.in_omf = in_omf_;
        if (all_)
            for (CommandLine::Source& s : out_.sources) s.language = *all_;
        if (no_libraries_) return;
        if (machine_ == Machine::Bits32) {
            out_.module.libraries = {library_, "OLDNAMES"};
            return;
        }
        switch (out_.target.model) {
        case Model::Medium: out_.module.libraries = {"MLIBCE"}; break;
        case Model::Compact: out_.module.libraries = {"CLIBCE"}; break;
        case Model::Large: case Model::Huge: out_.module.libraries = {"LLIBCE"}; break;
        default: out_.module.libraries = {"SLIBCE"}; break;
        }
        out_.module.libraries.emplace_back("OLDNAMES.LIB");
    }

    CommandLine& out_;
    Machine machine_;
    std::string code_;                  // the switches the target reads
    bool in_omf_ = false;               // /NF
    std::string library_ = "LIBC";
    bool no_libraries_ = false;         // /Zl
    std::optional<Language> all_;       // /TC, /TP
};

}  // namespace

CommandLine CommandLine::parse(const std::vector<std::string>& arguments, Machine machine, const std::function<std::optional<std::string>(const std::string&)>& read) {
    CommandLine out;
    std::vector<std::string> words;
    for (const std::string& a : arguments) {
        if (!a.starts_with('@')) {
            words.push_back(a);
            continue;
        }
        const std::string name = a.substr(1);
        if (const auto text = read(name)) {
            for (std::string& w : words_of(*text)) words.push_back(std::move(w));
        } else {
            out.said.push_back("Command line error D2022 : cannot open '" + name + "'");
        }
    }
    Reading(out, machine).run(words);
    return out;
}

std::string CommandLine::object_of(const Source& source) const {
    const std::string own = base_name(source.path) + ".obj";
    if (object.empty()) return own;
    if (object.ends_with('/') || object.ends_with('\\')) return object + own;
    return extension(object).empty() ? object + ".obj" : object;
}

}  // namespace cb::build::front
