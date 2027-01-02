#include "build/front/command_line.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <initializer_list>
#include <string_view>
#include <system_error>
#include <utility>

#include "build/switch_word.hpp"

namespace cb::build::front {

std::string lower_case(std::string_view s) {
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

namespace {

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
    if (o.starts_with('Z') && (has('r') || has('c') || has('g'))) return true;  // (checked pointers, _pascal names of any case, prototypes alone)
    if (o == "Mq") return true;                                                 // (QuickWin)
    if (starts({"ND", "NM", "NQ", "NV"})) return true;                             // (names of segments)
    if (o.starts_with('H') && o.size() > 1 && o[1] >= '0' && o[1] <= '9') return true;      // (names cut off)
    if (o.starts_with("QI")) return !o.ends_with('-');                          // (checks for the first Pentiums)
    if (is_16 && o.starts_with('O') && has('q')) return true;            // (p-code)
    if (is_16 && o.starts_with('A')) return has('h') && (has('s') || !has('l'));    // (near code and huge data)
    return false;
}

// The switches of Visual C++ 1.52c, or those of 2.0 and 4.0 (as their cl takes them); /Oh, /NC, /TC, /TP, /Fi and /vc are ours, and in 16 bits /Gz, /G4, /G5 and /Oy, which a module's rebuild gives.
bool is_known(std::string_view o, bool is_16) {
    const auto any = [](std::string_view what, std::initializer_list<std::string_view> all) { return std::ranges::find(all, what) != all.end(); };
    const auto starts = [&](std::initializer_list<std::string_view> all) { return std::ranges::any_of(all, [&](std::string_view s) { return o.starts_with(s); }); };
    const auto are_digits = [](std::string_view s) { return std::ranges::all_of(s, [](char c) { return c >= '0' && c <= '9'; }); };
    const auto only = [&](std::string_view letters) { return o.size() > 1 && o.find_first_not_of(letters, 1) == std::string_view::npos; };
    if (any(o, {"c", "C", "E", "EP", "P", "J", "X", "u", "w", "WX", "nologo", "help", "HELP", "?", "batch", "Bd", "TC", "TP", "Zp", "vmb", "vmg", "vmm", "vms", "vmv", "vd0", "vd1", "Yd"})) return true;
    if (o.starts_with('W') || o.starts_with('H')) return o.size() > 1 && are_digits(o.substr(1));
    if (starts({"V", "Yc", "Yu", "YX", "Yl", "Fa", "Fc", "Fd", "Fe", "Fi", "Fl", "Fm", "Fo", "Fp", "Fr", "FR"})) return true;
    switch (o[0]) {
    case 'A': return is_16 && only("TSMCLHslnfhdwu");
    case 'G':
        if (is_16) {
            if (any(o, {"GA", "GD", "Gx-"})) return true;
            if (starts({"GE"})) return o.find_first_not_of("adefmrs", 2) == std::string_view::npos;
            if (starts({"Gt", "Gp"})) return are_digits(o.substr(2));
            return only("012345cdefhinqrswWxyz");
        }
        return only("345Bdefhrsyz") || (starts({"Gs"}) && are_digits(o.substr(2))) || any(o, {"GF", "GX", "GX-", "GR", "GR-", "Gm", "Gm-", "Gi", "Gi-", "GT", "GZ"});
    case 'O': {
        if (o == "O") return true;
        if (o == "Ox-" || o == "Oh-") return false;
        const std::string_view letters = is_16 ? "12abcdefghilnopqrstvwxyzV" : "12abdghiopstwxy";
        for (std::size_t i = 1; i < o.size(); ++i) {
            const bool is_number = o[i] >= '0' && o[i] <= '9' && (o[i - 1] == 'b' || o[i - 1] == 'V');
            const bool is_off = o[i] == '-' && std::string_view(is_16 ? "fopvy" : "py").find(o[i - 1]) != std::string_view::npos;
            if (!is_number && !is_off && letters.find(o[i]) == std::string_view::npos) return false;
        }
        return true;
    }
    case 'Z':
        for (std::size_t i = 1; i < o.size(); ++i) {
            if (o[i] == 'p') {
                while (i + 1 < o.size() && o[i + 1] >= '0' && o[i + 1] <= '9') ++i;
            } else if (std::string_view(is_16 ? "acdegilnrs" : "adegilns").find(o[i]) == std::string_view::npos && o != "Z7") {
                return false;
            }
        }
        return o.size() > 1;
    case 'F':
        if (o.size() > 1 && o[1] == 'P') return is_16 && any(o.substr(2), {"a", "c", "c87", "i", "i87"});
        return is_16 ? starts({"Fs"}) : starts({"FA"});
    case 'M': return any(o, {"MD", "ML", "MT"}) || (is_16 ? o == "Mq" : any(o, {"MDd", "MLd", "MTd"}));
    case 'L': return is_16 ? any(o, {"Lc", "Ld", "Ln", "Lp", "Lr", "Lw"}) : any(o, {"LD", "LDd"});
    case 'N': return is_16 && starts({"ND", "NM", "NQ", "NV"});
    case 'B': return is_16 && starts({"Bm"}) && are_digits(o.substr(2));
    case 'v': return !is_16 && starts({"vc"}) && Target::version_of(o.substr(2)) != 0;
    case 'S': return is_16 && starts({"Sl", "Sp", "Ss", "St"});
    case 'Q': return !is_16 && starts({"QI"});
    case 'f': return is_16 && any(o, {"f", "f-"});
    case 'q': return is_16 && o == "qc";
    default: return false;
    }
}

bool is_folder(const std::string& path) { return path.ends_with('/') || path.ends_with('\\'); }

class Reading {
public:
    Reading(CommandLine& out, Machine machine) : out_(out), machine_(machine) {}

    void run(const std::vector<std::string>& words) {
        for (std::size_t i = 0; i < words.size(); ++i) {
            const std::string_view w = words[i];
            if (w.empty()) continue;
            if (!is_switch_word(w)) {
                file(w);
                continue;
            }
            const std::string_view option = w.substr(1);
            if (option == "link") {
                out_.link.arguments.assign(words.begin() + static_cast<std::ptrdiff_t>(i) + 1, words.end());
                break;
            }
            // Those whose text may be the next word.
            const auto text = [&](std::size_t skip) {
                if (option.size() > skip || i + 1 == words.size()) return std::string(option.substr(skip));
                return words[++i];
            };
            if (option.starts_with("FI")) out_.forced_includes.push_back(text(2));
            else if (option.starts_with("I")) out_.include_folders.push_back(text(1));
            else if (option.starts_with("D")) {
                out_.assembly.definitions.push_back(text(1));
                out_.definitions.push_back(definition(out_.assembly.definitions.back()));
            }
            else if (option.starts_with("U")) out_.definitions.push_back("!" + text(1));
            else if (option.starts_with("Tc") || option.starts_with("Tp")) source(text(2), option[1] == 'c' ? Language::C : Language::Cpp);
            else if (option.starts_with("Ta") && is_16()) assembly(text(2));
            else if (option.starts_with("MA") && is_16()) for_assembler(option.substr(2));
            else if (option.starts_with("NT") && is_16()) out_.module.code_segment = text(2);
            else if (option.starts_with("NC") && is_16()) out_.module.code_class = text(2);
            else if (option.starts_with("NH") && is_16()) out_.module.frame_helper = text(2);
            else if (option == "NF") for_rebuild_ = true;
            else if (option == "NV") out_.names_never_set = true;
            else if (option == "F" || (option.starts_with("F") && option[1] >= '0' && option[1] <= '9')) stack(text(1));
            else if (option == "V" || option == "H" || option == "W") one(std::string(option) + text(1));
            else if (!option.empty()) one(option);
        }
        finish();
    }

private:
    bool is_16() const { return machine_ == Machine::Bits16; }

    // /DNAME is NAME=1; # may stand for =
    static std::string definition(std::string d) {
        const std::size_t at = d.find_first_of("=#");
        if (at == std::string::npos) return d + "=1";
        d[at] = '=';
        return d;
    }

    void error(int number, const std::string& text) { out_.said.push_back("Command line error D" + std::to_string(number) + " : " + text); }
    void warning(int number, const std::string& text) { out_.said.push_back("Command line warning D" + std::to_string(number) + " : " + text); }

    void source(std::string path, Language language) {
        out_.link.pieces.push_back({path, out_.sources.size()});
        out_.sources.push_back({std::move(path), language});
    }

    // A file for the assembler: cl of 16 bits starts MASM, that of 32 bits knows no such files.
    void assembly(std::string path) {
        source(std::move(path), Language::C);
        out_.sources.back().is_assembly = true;
    }
    void for_assembler(std::string_view argument) {
        if (argument.empty()) warning(4020, "'/MA' : missing argument; option ignored");
        else out_.assembly.arguments.emplace_back(argument);
    }

    // What is for the linker only
    void not_compiled(std::string_view w) { not_compiled_.emplace_back(w); }

    void file(std::string_view w) {
        const std::string e = lower_case(extension(w));
        if (e == ".c" || e == ".cpp" || e == ".cxx" || e == ".cc") return source(std::string(w), e == ".c" ? Language::C : Language::Cpp);
        if (e == ".asm" && is_16()) return assembly(std::string(w));
        not_compiled(w);
        if (e == ".lib") out_.link.libraries.emplace_back(w);
        else if (e == ".def") out_.link.definitions = w;
        else if (e == ".res" && !is_16() && !out_.link.resources.empty()) out_.link.arguments.emplace_back(w);
        else if (e == ".res" && !is_16()) out_.link.resources = w;     // (LINK of 16 bits takes it for an object file; RC puts resources in)
        else {
            if (e != ".obj" && !is_16()) warning(4024, "unrecognized source file type '" + std::string(w) + "', object file assumed");
            out_.link.pieces.push_back({std::string(w), std::nullopt});
        }
    }

    // What takes the place of what: the last one, and /Fa beside /FA only names the file. In 16 bits /Fc goes before /Fl, and both before /Fa.
    void listing(std::string_view o) {
        const std::string word = "'/" + std::string(o) + "'";
        const char kind = o[1];
        std::optional<CommandLine::CodeListing>& now = out_.code_listing;
        CommandLine::CodeListing made;
        if (kind != 'A') made.path = o.substr(2);
        made.form = {kind == 'c' || kind == 'l', kind == 'c'};
        if (kind == 'A') {
            const std::string_view letters = o.substr(2);
            const bool is_known_form = letters.find_first_not_of("cs") == std::string_view::npos;
            if (!is_known_form) warning(4015, "invalid assembly listing configuration " + word);
            else made.form = {letters.find('c') != std::string_view::npos, letters.find('s') != std::string_view::npos};
        }
        made.ending = made.form.with_bytes ? ".cod" : ".asm";
        if (now && is_16()) {
            const char before = listing_word_[3];
            if (kind != before) {
                const char* const why = kind == 'a' || before == 'a' ? "listing overrides assembly output" : "combined listing overrides object listing";
                warning(kind == 'a' || before == 'a' ? 4001 : 4013, why);
            }
            if ((kind == 'a' && before != 'a') || (kind == 'l' && before == 'c')) return;
        } else if (now) {
            const bool is_name = kind == 'a' && listing_word_[3] == 'A', is_form = kind == 'A' && listing_word_[3] == 'a';
            if (is_name) {
                now->path = made.path;
                return;
            }
            if (is_form) made.path = now->path;
            else warning(4025, "overriding " + listing_word_ + " with " + word);
        }
        listing_word_ = word;
        now = std::move(made);
    }

    // /F: 16 bits write it as a hexadecimal number
    void stack(const std::string& number) {
        const bool is_hex = is_16() || number.starts_with("0x") || number.starts_with("0X");
        const std::string_view digits = std::string_view(number).substr(number.starts_with("0x") || number.starts_with("0X") ? 2 : 0);
        const auto [end, fault] = std::from_chars(digits.data(), digits.data() + digits.size(), out_.link.stack, is_hex ? 16 : 10);
        if (fault != std::errc() || end != digits.data() + digits.size()) error(2021, "invalid numeric argument '/F" + number + "'");
    }

    void one(std::string_view o) {
        // (/G2sA is /G2s /GA: these two capitals may stand among the letters of the others)
        if (is_16() && o.size() > 2 && o[0] == 'G' && o[1] != 'E') {
            if (const std::size_t at = o.find_first_of("AD", 1); at != std::string_view::npos) {
                one("G" + std::string(1, o[at]));
                return one(std::string(o.substr(0, at)) + std::string(o.substr(at + 1)));
            }
        }
        if (!is_known(o, is_16())) return error(2021, "unknown switch '/" + std::string(o) + "'");
        if (is_beyond(o, is_16())) return error(2021, "not compiled: the switch '/" + std::string(o) + "'");
        if (o == "help" || o == "HELP" || o == "batch") return;       // (what is done without them)
        switch (o[0]) {
        case 'A': case 'G': case 'O': case 'J': case 'v': code_ += " /" + std::string(o); return;
        case 'E': case 'P':
            out_.action = o == "P" ? CommandLine::Action::PreprocessToFile : CommandLine::Action::Preprocess;
            if (o == "EP") out_.with_lines = false;
            return;
        case 'c': out_.only_compiles = true; return;
        case 'F':
            if (o.starts_with("FP")) code_ += " /" + std::string(o);
            else if (o.starts_with("Fm")) out_.link.map = o.substr(2);
            else if (o.starts_with("Fo") || o.starts_with("Fe") || o.starts_with("Fi")) {
                if (o.size() == 2) return warning(4020, "'/" + std::string(o) + "' : missing argument; option ignored");
                (o[1] == 'o' ? out_.object : o[1] == 'e' ? out_.link.program : out_.preprocessed) = o.substr(2);
            } else if (o.starts_with("FR") || o.starts_with("Fr")) {
                out_.browser_file = o.substr(2);
            } else if (o.starts_with("Fs")) {
                out_.assembly.listing = o.substr(2);
            } else if (o.starts_with("Fa") || o.starts_with("FA") || o.starts_with("Fc") || o.starts_with("Fl")) {
                listing(o);
            }
            return;                                 // (/Fd, /Fp: files that are not made)
        case 'M': runtime(o[1], o.ends_with('d')); return;
        case 'L':
            if (is_16()) {
                special_library_ = o[1];
                return;
            }
            out_.link.is_library = true;
            if (library_ == "LIBC") library_ = "LIBCMT";
            if (o == "LDd") library_ += "D";
            is_threaded_ = true;
            return;
        case 'T': all_ = o[1] == 'C' ? Language::C : Language::Cpp; return;
        case 'W': case 'w':
            if (o == "w") out_.warning_level = 0;
            else if (o == "WX") out_.warnings_are_errors = true;
            else if (o.size() == 2 && o[1] <= '4') out_.warning_level = o[1] - '0';
            else {
                warning(4014, "invalid value '" + std::string(o.substr(1)) + "' for '/W'; assuming '1'");
                out_.warning_level = 1;
            }
            return;
        case 'X': out_.no_standard_folders = true; return;
        case 'u': out_.no_predefined = true; return;
        case 'Z': letters(o.substr(1)); return;
        default: return;                            // (/C comments left in, /Y precompiled headers, /V versions, /H long names, /nologo ...)
        }
    }

    // /Zip1 is /Zi /Zp1
    void letters(std::string_view all) {
        for (std::size_t i = 0; i < all.size(); ++i) {
            switch (all[i]) {
            case 's': out_.action = CommandLine::Action::CheckOnly; break;
            case 'l': no_libraries_ = true; break;
            case 'd': out_.line_numbers = true; break;
            case 'i': case '7': out_.line_numbers = out_.symbols = true; break;
            case 'p': {
                const std::size_t end = std::min(all.find_first_not_of("0123456789", i + 1), all.size());
                const std::string_view number = all.substr(i + 1, end - i - 1);
                if (number.empty() || number == "1" || number == "2" || number == "4" || (!is_16() && (number == "8" || number == "16"))) code_ += " /Zp" + std::string(number);
                else error(2021, "invalid numeric argument '/Zp" + std::string(number) + "'");
                i = end - 1;
                break;
            }
            default: code_ += std::string(" /Z") + all[i]; break;
            }
        }
    }

    // /MD, /MT, /ML: for 16 bits they name a large model whose stack is its own, too
    void runtime(char which, bool is_debug) {
        if (is_16()) {
            runtime_ = which;
            return;
        }
        library_ = which == 'T' ? "LIBCMT" : which == 'D' ? "MSVCRT" : "LIBC";
        is_threaded_ = which != 'L';
        is_shared_ = which == 'D';
        is_debug_ = is_debug;
        if (is_debug) library_ += "D";
    }

    void finish() {
        if (is_16() && runtime_ != 0) {
            code_ = " /ALw /G2" + std::string(runtime_ == 'L' ? " /FPa" : "") + code_;
            is_threaded_ = true;
            is_shared_ = runtime_ == 'D';
        }
        for (const auto& [is_on, name] : {std::pair{is_debug_, "_DEBUG=1"}, {is_shared_, "_DLL=1"}, {is_threaded_, "_MT=1"}})
            if (is_on && !out_.no_predefined) out_.definitions.insert(out_.definitions.begin(), name);
        if (is_16()) entries_for_windows();
        out_.target = Target::of_switches(for_rebuild_ ? code_ + " /NF" : code_, machine_);
        if (!is_16()) {
            for (const auto& [name, is_done] : {std::pair{"/GX", out_.target.exceptions}, {"/GR", out_.target.type_information}})
                if (!is_done && (code_ + ' ').find(std::string(" ") + name + ' ') != std::string::npos) warning(4002, "ignoring unknown option '" + std::string(name) + "'");
        }
        out_.target.names_code_segment = !out_.module.code_segment.empty();
        out_.target.in_omf = for_rebuild_ && !is_16();
        out_.target.asks_for_floats = !for_rebuild_;
        const bool is_calls = code_.find(" /FPa") != std::string::npos, is_87 = code_.find("87") != std::string::npos;
        if (is_16() && runtime_ != 0 && out_.target.processor < 2) error(2016, "'/G0' or '/G1' and '/M" + std::string(1, runtime_) + "' command-line options are incompatible");
        if (is_16() && ((runtime_ == 'L' && is_87) || (runtime_ != 0 && runtime_ != 'L' && is_calls))) error(2016, "'/M" + std::string(1, runtime_) + "' and '/FP" + (is_87 ? "...87" : "a") + "' command-line options are incompatible");
        kinds_of_files();
        if (all_)
            for (CommandLine::Source& s : out_.sources) s.language = *all_;
        if (out_.sources.size() > 1 && !out_.object.empty() && !out_.object.ends_with('/') && !out_.object.ends_with('\\')) error(2036, "'/Fo" + out_.object + "' not allowed with multiple source files");
        if (const auto& l = out_.code_listing; l && !is_16() && out_.sources.size() > 1 && !l->path.empty() && !is_folder(l->path)) error(2036, listing_word_ + " not allowed with multiple source files");
        if (const auto& b = out_.browser_file; b && out_.sources.size() > 1 && !b->empty() && !is_folder(*b)) error(2036, "'/FR" + *b + "' not allowed with multiple source files");
        if (!no_libraries_) out_.module.libraries = libraries(is_calls, is_87);
        if (is_16()) for_windows(is_calls, is_87);
    }

    void kinds_of_files() {
        const bool is_preprocessed = out_.action == CommandLine::Action::Preprocess || out_.action == CommandLine::Action::PreprocessToFile;
        if (is_preprocessed)
            for (CommandLine::Source& s : out_.sources) s.is_assembly = false;
        if ((!out_.only_compiles && out_.action == CommandLine::Action::Compile) || not_compiled_.empty()) return;
        if (!is_16())
            for (const std::string& f : not_compiled_) warning(4027, "source file '" + f + "' ignored");
        if (!out_.sources.empty()) return;
        warning(4021, "no action performed");
        out_.has_nothing_to_do = true;
    }

    // /GA, /GD, /Gw and /GW exclude each other, and /GEx is for the first two.
    void entries_for_windows() {
        std::string_view one;
        bool has_ge = false;
        for (std::size_t at = 0; (at = code_.find(" /G", at)) != std::string::npos; at += 3) {
            const std::string_view o = std::string_view(code_).substr(at + 3, code_.find(' ', at + 1) - at - 3);
            if (o.starts_with('E')) has_ge |= o.find_first_of("admrs") != std::string_view::npos;
            for (const std::string_view w : {"A", "D", "w", "W"}) {
                if (o != w && ((w != "w" && w != "W") || o.starts_with('E') || o.find(w) == std::string_view::npos)) continue;
                if (!one.empty() && one != w) return error(2016, "'/G" + std::string(one) + "' and '/G" + std::string(w) + "' command-line options are incompatible");
                one = w;
            }
        }
        if (!has_ge || one == "A" || one == "D") return;
        warning(4007, "'/GExxx' requires '/GA or /GD'; option ignored");
        for (std::size_t at = 0; (at = code_.find(" /GE", at)) != std::string::npos;) code_.erase(at, std::min(code_.find(' ', at + 1), code_.size()) - at);
    }

    // The libraries of a program or library for Windows (/GA, /GD, /Lw, /Ld), and those of /Lp, /Lc and /Lr, which this version has not.
    void for_windows(bool is_calls, bool is_87) {
        const char which = special_library_ != 0 ? special_library_ : out_.target.is_library ? 'd' : out_.target.exports_ds == Target::ExportsDs::Application ? 'w' : 'n';
        if (which == 'n' || runtime_ != 0) return;
        const char model = model_letter(), floats = is_87 ? '7' : is_calls ? 'A' : 'E';
        out_.link.without_library = std::string(1, model) + "LIBC" + floats;
        const std::string kind = std::string(is_calls ? "A" : "E") + (which == 'p' ? 'P' : which == 'c' || which == 'r' ? 'R' : 'W');
        out_.link.system_libraries = {std::string(1, model) + (which == 'd' ? "DLLC" : "LIBC") + kind};
        if (kind[1] == 'W') out_.link.system_libraries.emplace_back("LIBW");
    }
    char model_letter() const {
        switch (out_.target.model) {
        case Model::Medium: return 'M';
        case Model::Compact: return 'C';
        case Model::Large: case Model::Huge: return 'L';
        default: return 'S';
        }
    }

    std::vector<std::string> libraries(bool is_calls, bool is_87) const {
        if (!is_16()) return {library_, "OLDNAMES"};
        if (runtime_ == 'D') return {};
        if (runtime_ != 0) return {"OLDNAMES.LIB", runtime_ == 'T' ? "LLIBCMT.LIB" : "LLIBCDLL.LIB"};
        return {std::string(1, model_letter()) + "LIBC" + (is_87 ? '7' : is_calls ? 'A' : 'E'), "OLDNAMES.LIB"};
    }

    CommandLine& out_;
    Machine machine_;
    std::string code_;                  // the switches the target reads
    bool for_rebuild_ = false;          // /NF: 32-bit objects as OMF, and no __fltused
    std::string library_ = "LIBC";      // 32 bits
    char runtime_ = 0;                  // 16 bits: D, T or L of /MD, /MT, /ML
    char special_library_ = 0;          // 16 bits: the letter of /Lw, /Ld ...
    bool is_threaded_ = false, is_shared_ = false, is_debug_ = false;
    std::vector<std::string> not_compiled_;
    std::string listing_word_;              // the last switch for a listing of the code, as it was written
    bool no_libraries_ = false;         // /Zl
    std::optional<Language> all_;       // /TC, /TP
};

}  // namespace

CommandLine CommandLine::parse(const std::vector<std::string>& arguments, Machine machine, const std::function<std::optional<std::string>(const std::string&)>& read, std::string_view before) {
    CommandLine out;
    std::vector<std::string> words, given = words_of(before);
    given.insert(given.end(), arguments.begin(), arguments.end());
    for (const std::string& a : given) {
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

std::string CommandLine::listing_of(const Source& source, const std::string& path, const std::string& ending) const {
    const std::string own = base_name(source.path) + ending;
    const bool is_first = &source == sources.data();
    if (path.empty() || (!is_first && !is_folder(path))) return own;
    if (is_folder(path)) return path + own;
    return extension(path).empty() ? path + ending : path;
}
std::string CommandLine::code_listing_of(const Source& source) const { return listing_of(source, code_listing->path, code_listing->ending); }
std::string CommandLine::browser_file_of(const Source& source) const { return listing_of(source, *browser_file, ".sbr"); }
std::string CommandLine::source_listing_of(const Source& source) const { return listing_of(source, *assembly.listing, ".lst"); }

std::string CommandLine::object_of(const Source& source) const {
    const std::string own = base_name(source.path) + ".obj";
    if (object.empty()) return own;
    if (object.ends_with('/') || object.ends_with('\\')) return object + own;
    return extension(object).empty() ? object + ".obj" : object;
}

}  // namespace cb::build::front
