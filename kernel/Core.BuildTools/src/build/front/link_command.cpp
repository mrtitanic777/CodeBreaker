#include "build/front/link_command.hpp"

#include <algorithm>
#include <bit>
#include <cctype>
#include <charconv>
#include <format>
#include <map>
#include <optional>
#include <set>
#include <system_error>
#include <utility>

#include "build/front/archive.hpp"

namespace cb::build::front {
namespace {

std::uint32_t number_at(std::string_view bytes, std::size_t at, int size) {
    std::uint32_t v = 0;
    for (int i = 0; i < size && at + static_cast<std::size_t>(i) < bytes.size(); ++i) v |= static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[at + static_cast<std::size_t>(i)])) << (8 * i);
    return v;
}

// The names an object file (COFF) defines for others.
std::set<std::string> defined_names(std::string_view object) {
    std::set<std::string> out;
    constexpr std::size_t kSymbol = 18;
    constexpr std::uint32_t kExternal = 2;
    if (number_at(object, 0, 2) != 0x14C) return out;
    const std::size_t symbols = number_at(object, 8, 4), count = number_at(object, 12, 4), names = symbols + count * kSymbol;
    if (symbols > object.size() || count > object.size() / kSymbol || names > object.size()) return out;
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t at = symbols + i * kSymbol;
        const auto section = static_cast<std::int16_t>(number_at(object, at + 12, 2));
        if (section > 0 && number_at(object, at + 16, 1) == kExternal) {
            const bool is_long = number_at(object, at, 4) == 0;
            std::string_view name = is_long ? object.substr(std::min(object.size(), names + number_at(object, at + 4, 4))) : object.substr(at, 8);
            name = name.substr(0, name.find('\0'));
            out.emplace(name);
        }
        i += number_at(object, at + 17, 1);
    }
    return out;
}

// 1000, 0x1000
std::optional<std::uint32_t> number_of(std::string_view s) {
    const bool is_hex = s.starts_with("0x") || s.starts_with("0X");
    if (is_hex) s.remove_prefix(2);
    std::uint32_t v = 0;
    const auto [end, fault] = std::from_chars(s.data(), s.data() + s.size(), v, is_hex ? 16 : 10);
    if (s.empty() || fault != std::errc() || end != s.data() + s.size()) return std::nullopt;
    return v;
}

// An object file with this among its constants.
std::vector<std::uint8_t> object_of_constants(std::string_view text);

std::string in_marks(std::string_view name) { return "'" + std::string(name) + "'"; }

class Planning {
public:
    Planning(const CommandLine& command, const ReadFile& read) : command_(command), read_(read) {}

    LinkPlan run(const std::vector<std::string>& objects, const std::vector<std::string>& folders) {
        objects_ = objects;
        libraries_ = command_.link.libraries;
        resources_ = command_.link.resources;
        is_library_ = command_.link.is_library;
        if (command_.link.stack != 0) sizes("stack", "stack", std::to_string(command_.link.stack));
        is_debugged_ = command_.line_numbers;             // (cl hands /DEBUG on with /Zd, /Zi and /Z7)
        for (const std::string& a : command_.link.arguments) argument(a);
        std::set<std::string> seen;
        std::erase_if(objects_, [&](const std::string& o) {
            const bool again = !seen.insert(lower_case(o)).second;
            if (again) out_.warnings.push_back(o + " : warning LNK4042: object specified more than once; extras ignored");
            return again;
        });
        if (definitions_.empty()) definitions_ = command_.link.definitions;
        if (!definitions_.empty()) {
            const std::size_t before = out_.said.size();
            read_definitions();
            if (out_.said.size() != before) error(1141, "failure during build of exports file");
        }
        look_at_objects();
        find_exports();
        if (objects_.empty()) error(1561, "entry point must be defined");
        names();

        std::vector<std::string> d;
        d.push_back("option quiet, caseexact");
        d.push_back(std::string("format windows nt") + (is_library_ ? " dll" : ""));
        d.push_back("option rdata, likelink32");
        out_.has_debug_information = is_debugged_ && has_code_view_;
        if (out_.has_debug_information) d.push_back("debug codeview all");
        if (is_incremental_ && leaves_out_ == true) out_.warnings.push_back("LINK : warning LNK4075: ignoring /INCREMENTAL due to /OPT specification");
        if (leaves_out_.value_or(!is_debugged_ && !is_incremental_)) d.push_back("option unusedcomdats");
        d.push_back("option onedefinition");
        d.push_back(takes_two_ ? "option redefsok" : "option noredefsok");
        const std::string start = entry();
        d.push_back("disable 1171");       // (a function of the library that its import library also has)
        const bool is_first = command_.target.version < 1000;     // (the numbers of LINK 2.50, Visual C++ 2.0's; 4.0's was not there to be asked)
        if (version_.empty()) version_ = is_first ? "3.10" : "4.0";
        d.push_back("runtime " + subsystem_ + "=" + version_);
        if (is_first) d.push_back("option osversion=1.0, linkversion=2.50");
        d.push_back("option heapsize=0x100000");
        d.push_back("commit stack=4096, heap=4096");      // (as LINK, unless /STACK or /HEAP say more)
        d.push_back("name " + in_marks(out_.program));
        d.push_back("option offset=" + std::to_string(base_ ? *base_ : is_library_ ? 0x10000000u : 0x400000u));
        if (!start.empty()) d.push_back("option start=" + in_marks(start));
        if (!resources_.empty()) d.push_back("option resource=" + in_marks(resources_));
        if (command_.link.map || map_) d.push_back("option map=" + in_marks(map_name()));
        if (!out_.import_list.empty()) d.push_back("option impfile=" + in_marks(out_.import_list));
        d.insert(d.end(), more_.begin(), more_.end());
        for (const std::string& o : objects_) d.push_back("file " + in_marks(o));
        if (!description_.empty()) {
            constexpr const char* kObject = "description.obj";       // in memory only
            d.push_back("file " + in_marks(kObject));
            out_.files.emplace_back(kObject, object_of_constants(description_));
        }
        for (const std::string& f : folders) d.push_back("libpath " + in_marks(f));
        for (const std::string& l : libraries_)
            if (!read_(l) && std::ranges::none_of(folders, [&](const std::string& f) { return read_(f + "/" + l).has_value(); })) error(1104, "cannot open file \"" + l + "\"");
        for (const std::string& l : libraries_) d.push_back("library " + in_marks(l));
        out_.directives = std::move(d);
        return std::move(out_);
    }

private:
    void error(int number, const std::string& text, const std::string& in = "LINK") { out_.said.push_back(in + " : error LNK" + std::to_string(number) + ": " + text); }
    void warning(int number, const std::string& text, const std::string& in = "LINK") { out_.warnings.push_back(in + " : warning LNK" + std::to_string(number) + ": " + text); }

    // What is no object file at all is not for the linker.
    void look_at_objects() {
        for (const std::string& o : objects_) {
            const auto bytes = read_(o);
            if (!bytes) continue;           // (the linker says so)
            constexpr std::uint32_t kCoff = 0x14C, kOmf = 0x80, kOmfLibrary = 0xF0;
            constexpr std::size_t kHeader = 20, kSymbol = 18;
            const std::uint32_t first = number_at(*bytes, 0, 1);
            const bool is_coff = bytes->size() >= kHeader && number_at(*bytes, 0, 2) == kCoff;
            if (!is_coff && first != kOmf && first != kOmfLibrary && !bytes->starts_with("!<arch>\n")) {
                error(1136, "invalid or corrupt file", o);
            } else if (const std::uint64_t names = number_at(*bytes, 8, 4) + std::uint64_t{kSymbol} * number_at(*bytes, 12, 4); is_coff && names > bytes->size()) {
                error(1106, std::format("invalid file or disk full: cannot seek to 0x{:X}", names), o);
            }
        }
    }
    // major[.minor]
    static bool is_version(std::string_view s) {
        const std::size_t dot = std::min(s.find('.'), s.size());
        const auto is_number = [](std::string_view n) { return !n.empty() && n.find_first_not_of("0123456789") == std::string_view::npos; };
        return is_number(s.substr(0, dot)) && (dot == s.size() || is_number(s.substr(dot + 1)));
    }
    void check_version(std::string& version) {
        if (is_version(version)) return;
        warning(4010, "invalid version number " + version + "; default version assumed");
        version.clear();
    }
    void option(const std::string& text) { more_.push_back("option " + text); }

    // reserve[,commit], both in full double words; a heap is a page at least
    void sizes(const std::string& reserve, const std::string& commit, const std::string& value) {
        const auto full = [](std::string_view s) { return (number_of(s).value_or(0) + 3) / 4 * 4; };
        const std::size_t comma = std::min(value.find(','), value.size());
        const std::uint32_t all = full(std::string_view(value).substr(0, comma));
        if (all != 0) option(reserve + "=" + std::to_string(commit == "heap" ? std::max(all, 4096u) : all));
        if (comma < value.size()) more_.push_back("commit " + commit + "=" + std::to_string(full(std::string_view(value).substr(comma + 1))));
    }

    void file(const std::string& name) {
        const std::string e = lower_case(extension(name));
        if (e == ".lib") libraries_.push_back(name);
        else if (e == ".res" && resources_.empty()) resources_ = name;
        else if (e == ".res" && resources_ == name) out_.warnings.push_back(name + " : warning LNK4042: object specified more than once; extras ignored");
        else if (e == ".res") out_.warnings.push_back(name + " : warning LNK4059: " + resources_ + " already specified; additional resource file ignored");
        else objects_.push_back(name);
    }

    // One option of Microsoft's LINK.
    void argument(const std::string& a) {
        if (a.empty()) return;
        if (a[0] != '/' && a[0] != '-') return file(a);
        const std::size_t colon = std::min(a.find(':'), a.size());
        const std::string name = lower_case(std::string_view(a).substr(1, colon - 1)), value = colon < a.size() ? a.substr(colon + 1) : "";
        const auto number = [&](std::string_view s) {
            const auto n = number_of(s);
            if (!n) error(1147, "invalid number specified with option \"" + a + "\"");
            return n.value_or(0);
        };
        const auto wrong = [&] { error(1117, "syntax error in option \"" + a.substr(1) + "\""); };
        const auto check_sizes = [&] {
            const std::size_t comma = std::min(value.find(','), value.size());
            if (comma != 0) number(std::string_view(value).substr(0, comma));
            if (comma < value.size()) number(std::string_view(value).substr(comma + 1));
        };
        // reserve[,commit]
        if (name == "out") program_ = value;
        else if (name == "dll") is_library_ = true;
        else if (name == "entry") entry_ = value;
        else if (name == "noentry") has_entry_ = false;
        else if (name == "base") base_ = number(value);
        else if (name == "stack") check_sizes(), sizes("stack", "stack", value);
        else if (name == "heap") check_sizes(), sizes("heapsize", "heap", value);
        else if (name == "def") definitions_ = value;
        else if (name == "export") export_of(value);
        else if (name == "implib") out_.import_library = value;
        else if (name == "nodefaultlib" && value.empty()) option("nodefaultlibs");
        else if (name == "nodefaultlib") option("leaveoutlib=" + in_marks(value));
        else if (name == "defaultlib") {
            for (std::size_t at = 0; at <= value.size();) {
                const std::size_t end = std::min(value.find(',', at), value.size());
                if (end > at) libraries_.push_back(value.substr(at, end - at));
                at = end + 1;
            }
        }
        else if (name == "include") more_.push_back("reference " + in_marks(value));
        else if (name == "map") map_ = value;
        else if (name == "align") {
            const std::uint32_t n = number(value);
            if (std::has_single_bit(n)) option("objalign=" + std::to_string(n));
            else warning(4043, "invalid /ALIGN value " + value + " (must be power of 2); assumed default");
        } else if (name == "version") {
            std::string version = value;
            check_version(version);
            if (!version.empty()) option("version=" + version);
        } else if (name == "force") {
            const std::string which = lower_case(value);
            if (!which.empty() && which != "multiple" && which != "unresolved") return wrong();
            if (which != "multiple") option("undefsok");
            if (which != "unresolved") takes_two_ = true;
        } else if (name == "opt") {
            const std::string which = lower_case(value);
            if (which == "ref" || which == "noref") leaves_out_ = which == "ref";
            else wrong();
        } else if (name == "debug") {
            is_debugged_ = true;
        } else if (name == "debugtype") {
            has_code_view_ = lower_case(value) != "coff";
            if (!has_code_view_) out_.warnings.push_back("LINK : warning: " + a + " : not done by this linker: the program has no debug information");
        }
        else if (name == "fixed") option("norelocs");
        else if (name == "subsystem") subsystem(value);
        else if (name == "section") {
            const std::size_t comma = std::min(value.find(','), value.size());
            if (comma == 0) return wrong();
            if (!section(value.substr(0, comma), comma < value.size() ? value.substr(comma + 1) : "")) error(1137, "invalid argument specified with /SECTION");
        }
        else if (name == "machine") {
            const std::string m = lower_case(value);
            if (m == "mips" || m == "m68k") error(1117, "option \"" + a.substr(1) + "\" is not supported");
            else if (m != "ix86" && m != "i386" && m != "x86") warning(4012, "invalid value \"" + value + "\", must be IX86, MIPS, or M68K; option ignored");
        } else if (name == "incremental") {
            const std::string which = lower_case(value);
            if (!which.empty() && which != "yes" && which != "no") return wrong();
            is_incremental_ = which != "no";       // (nothing is left out then, and that is all of it here)
        } else if (name == "release") {
            option("checksum");
        } else if (static const std::set<std::string> kNotYet = {"comment", "driver", "exetype", "mac", "macdata", "macres", "merge", "order", "profile", "stub", "vxd"}; kNotYet.contains(name)) {
            // (LINK does something with them that this one does not)
            error(1117, "option \"" + a.substr(1) + "\" is not supported");
        } else if (name != "nologo" && name != "pdb" && name != "verbose" && name != "warn") {
            // (those change how it links or what a debugger is told, not what the program does)
            out_.warnings.push_back("LINK : warning LNK4044: unrecognized option \"" + a.substr(1) + "\"; ignored");
        }
    }

    // R, W, E, S; D: thrown away once it was loaded. (LINK 2.50 takes K, L and P, too, and does nothing.) False: something else is among them.
    bool section(const std::string& name, const std::string& letters) {
        std::uint32_t flags = 0;
        for (const char c : lower_case(letters)) {
            const std::uint32_t f = c == 'r' ? 0x40000000u : c == 'w' ? 0x80000000u : c == 'e' ? 0x20000000u : c == 's' ? 0x10000000u : c == 'd' ? 0x02000000u : c == 'x' ? 0x00040000u : 0;
            if (f == 0 && c != 'k' && c != 'l' && c != 'p') return false;
            flags |= f;
        }
        more_.push_back(std::format("option sectionflags={}", in_marks(std::format("{}:{:X}", name, flags))));
        return true;
    }

    void subsystem(const std::string& value) {
        const std::size_t comma = std::min(value.find(','), value.size());
        subsystem_ = lower_case(std::string_view(value).substr(0, comma));
        if (comma < value.size()) {
            version_ = value.substr(comma + 1);
            check_version(version_);
        }
        if (subsystem_ == "posix") {
            error(1117, "option \"subsystem:" + value + "\" is not supported");
        } else if (subsystem_ != "console" && subsystem_ != "windows" && subsystem_ != "native") {
            warning(4011, "unknown subsystem " + subsystem_ + "; default assumed");
            subsystem_.clear();
        }
    }

    // name[=internal][,@ordinal[,NONAME]][,DATA]
    void export_of(const std::string& text) {
        std::vector<std::string> words;
        std::string word;
        for (const char c : text) {
            if (c == ',') words.push_back(std::exchange(word, {}));
            else word += c;
        }
        words.push_back(word);
        put_export(words);
    }

    // words[0]: name or name=internal; then @ordinal, NONAME, DATA, PRIVATE
    void put_export(const std::vector<std::string>& words) {
        const std::size_t equals = std::min(words[0].find('='), words[0].size());
        const std::string name = words[0].substr(0, equals), internal = equals < words[0].size() ? words[0].substr(equals + 1) : "";
        std::string ordinal;
        bool is_private = false, has_name = true;
        for (std::size_t i = 1; i < words.size(); ++i) {
            const std::string w = lower_case(words[i]);
            if (w.starts_with('@')) {
                const std::string number = w == "@" && i + 1 < words.size() ? words[++i] : words[i].substr(1);      // (a space may stand between)
                const auto n = number_of(number);
                if (!n) error(1119, "invalid ordinal number \"" + number + "\"", definitions_.empty() ? "LINK" : definitions_);
                ordinal = "." + std::to_string(n.value_or(0));
            }
            else if (w == "noname") has_name = false;
            else if (w == "private") is_private = true;
            else if (w != "data" && w != "constant" && w != "residentname" && !w.empty()) error(1122, "invalid keyword \"" + words[i] + "\"", definitions_.empty() ? "LINK" : definitions_);
        }
        exports_.push_back({name, ordinal, internal, std::string(has_name ? "" : " noname") + (is_private ? " private" : "")});
        has_exports_ = true;
    }

    // An export's name is the source's: the objects have it as C or C++ writes it. A function of C goes ahead of C++'s; two of C++ are one too many.
    void find_exports() {
        std::map<std::string, std::string> all;         // who defines a name: the first object
        for (const std::string& o : objects_)
            for (const std::string& n : defined_names(read_(o).value_or(""))) all.try_emplace(n, o);
        bool is_clear = true;
        for (Export& e : exports_) {
            const std::string& wanted = e.internal.empty() ? e.name : e.internal;
            if (!wanted.empty() && !all.contains(wanted)) {
                std::vector<std::string> of_c, of_cpp;
                for (const auto& [n, object] : all) {
                    if (is_name_of_c(n, wanted)) of_c.push_back(n);
                    else if (n.starts_with("?" + wanted + "@")) of_cpp.push_back(n);
                }
                if (of_c.size() == 1 && !of_cpp.empty()) {
                    e.internal = of_c[0];
                } else if (of_c.empty() && of_cpp.size() > 1) {
                    const std::string in = definitions_;
                    warning(4022, "cannot find unique match for symbol \"" + wanted + "\"", in);
                    for (const std::string& n : of_cpp) warning(4002, n + " defined in " + all[n], in);
                    is_clear = false;
                }
            }
            more_.push_back("export " + in_marks(e.name) + e.ordinal + (e.internal.empty() ? "" : "=" + in_marks(e.internal)) + e.marks);
        }
        if (is_clear) return;
        error(1152, "cannot resolve one or more undecorated symbols");
        error(1141, "failure during build of exports file");
    }
    // _name, _name@8
    static bool is_name_of_c(std::string_view full, std::string_view name) {
        if (!full.starts_with('_') || full.substr(1, name.size()) != name) return false;
        const std::string_view rest = full.substr(1 + name.size());
        return rest.empty() || (rest.size() > 1 && rest[0] == '@' && rest.find_first_not_of("0123456789", 1) == std::string_view::npos);
    }

    void read_definitions() {
        const auto text = read_(definitions_);
        if (!text) return error(1104, "cannot open file \"" + definitions_ + "\"");
        description_ = description_of(*text);
        std::string part;
        for (std::vector<std::string>& l : lines_of_definitions(*text)) {
            if (l.empty()) continue;
            const std::string first = lower_case(l[0]);
            static const std::set<std::string> kParts = {"name", "library", "description", "stacksize", "heapsize", "exports", "sections", "segments", "imports", "version", "exetype", "code", "data", "stub", "subsystem", "protmode"};
            if (kParts.contains(first)) {
                part = first;
                l.erase(l.begin());
                if (l.empty() && part != "library") continue;
            }
            if (part.empty()) {
                warning(4017, l[0] + " statement not supported; ignored", definitions_);
            } else if (part == "exports") {
                put_export(l);
            } else if (part == "name" || part == "library") {
                if (part == "library") is_library_ = true;
                for (const std::string& w : l) {
                    if (lower_case(w).starts_with("base=")) base_ = number_of(std::string_view(w).substr(5));
                    else option("modname=" + in_marks(extension(w).empty() ? w + (part == "library" ? ".dll" : ".exe") : w));
                }
            } else if (part == "stacksize" || part == "heapsize") {
                sizes(part == "stacksize" ? "stack" : "heapsize", part == "stacksize" ? "stack" : "heap", l.size() > 1 ? l[0] + "," + l[1] : l[0]);
            } else if (part == "version") {
                option("version=" + l[0]);
            } else if (part == "description") {
                // (description_of)
            } else if (part == "subsystem") {
                subsystem(l[0]);
            } else if (part == "sections" || part == "segments") {
                std::string letters;
                bool is_known = true;
                for (std::size_t i = l.size() > 2 && lower_case(l[1]) == "class" ? 3 : 1; i < l.size(); ++i) {
                    static const std::map<std::string, std::string> kWords = {{"read", "r"}, {"write", "w"}, {"execute", "e"}, {"shared", "s"}, {"discardable", "d"}, {"readonly", "r"}, {"readwrite", "rw"},
                        {"executeread", "er"}, {"preload", ""}, {"nonshared", ""}, {"nondiscardable", ""}, {"single", ""}};
                    static const std::set<std::string> kOf16Bits = {"moveable", "movable", "fixed", "loadoncall", "pure", "iopl"};
                    const std::string w = lower_case(l[i]);
                    if (const auto known = kWords.find(w); known != kWords.end()) letters += known->second;
                    else if (kOf16Bits.contains(w)) out_.said.push_back(definitions_ + " : warning LNK4017: " + l[i] + " statement not supported; ignored");
                    else is_known = false;
                }
                if (!is_known || !section(l[0], letters)) error(1118, "syntax error in \"SECTIONS\" statement", definitions_);
            } else if (part != "exetype" && part != "code" && part != "data" && part != "protmode") {
                // (those are of 16 bits: LINK passes them over with a warning)
                error(1107, "module-definition statement not taken: '" + part + "'");
            }
        }
    }

    // The program's name, and those beside it.
    void names() {
        std::string name = !program_.empty() ? program_ : command_.link.program;
        const char* const ending = is_library_ ? ".dll" : ".exe";
        if (name.empty() || name.ends_with('/') || name.ends_with('\\')) {
            if (objects_.empty()) return;
            name += base_name(objects_[0]);
            name += ending;
        } else if (extension(name).empty()) {
            name += ending;
        }
        out_.program = name;
        const std::string stem = name.substr(0, name.size() - extension(name).size());
        if (out_.import_library.empty() && (is_library_ || has_exports_)) out_.import_library = stem + ".lib";
        if (!out_.import_library.empty()) out_.import_list = stem + ".imp";
    }

    std::string map_name() const {
        const std::string given = map_ && !map_->empty() ? *map_ : command_.link.map.value_or("");
        if (given.empty()) return out_.program.substr(0, out_.program.size() - extension(out_.program).size()) + ".map";
        return extension(given).empty() ? given + ".map" : given;
    }

    // Where it starts: the library's function for the program's kind, which the program's own function tells.
    std::string entry() {
        std::string own;
        bool are_all_there = !objects_.empty();
        for (const std::string& o : objects_) {
            const auto bytes = read_(o);
            if (!bytes) {           // (the linker says so)
                are_all_there = false;
                continue;
            }
            const std::set<std::string> names = defined_names(*bytes);
            for (const auto& [name, start] : {std::pair{"_WinMain@16", "_WinMainCRTStartup"}, {"_wWinMain@16", "_wWinMainCRTStartup"}, {"_main", "_mainCRTStartup"}, {"_wmain", "_wmainCRTStartup"}})
                if (own.empty() && names.contains(name)) own = start;
            if (!entry_.empty())
                for (const std::string& n : names)
                    if (n == entry_ || n == "_" + entry_ || (n.starts_with("_" + entry_ + "@") && n.find('@', entry_.size() + 2) == std::string::npos)) return with_subsystem(n, own);
        }
        if (!has_entry_) return with_subsystem("", own);
        if (!entry_.empty()) return with_subsystem("_" + entry_, own);
        if (is_library_) return with_subsystem("__DllMainCRTStartup@12", own);
        if (subsystem_ == "native") return "_NtProcessStartup";
        // (without /SUBSYSTEM an object tells it, no library)
        if (own.empty() && subsystem_.empty() && are_all_there) error(1561, "entry point must be defined");
        if (own.empty()) own = subsystem_ == "windows" ? "_WinMainCRTStartup" : "_mainCRTStartup";      // (from a library; or the linker says that it is missing)
        return with_subsystem(own, own);
    }
    std::string with_subsystem(std::string start, const std::string& own) {
        if (subsystem_.empty()) subsystem_ = is_library_ || own.find("WinMain") != std::string::npos ? "windows" : "console";
        return start;
    }

    struct Export {
        std::string name, ordinal, internal, marks;
    };

    const CommandLine& command_;
    const ReadFile& read_;
    std::vector<Export> exports_;
    LinkPlan out_;
    std::vector<std::string> objects_, libraries_, more_;
    std::string program_, definitions_, resources_, entry_, subsystem_, version_, description_;
    std::optional<std::string> map_;
    std::optional<std::uint32_t> base_;
    std::optional<bool> leaves_out_;                // what nothing refers to; /DEBUG and /INCREMENTAL:YES keep it unless /OPT:REF is said
    bool is_incremental_ = false;
    bool is_debugged_ = false, has_code_view_ = true, takes_two_ = false;
    bool is_library_ = false, has_entry_ = true, has_exports_ = false;
};

// ---- an import library

using Bytes = std::vector<std::uint8_t>;

void put(Bytes& to, std::uint32_t v, int size) {
    for (int i = 0; i < size; ++i) to.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
}
void put(Bytes& to, std::string_view text) { to.insert(to.end(), text.begin(), text.end()); }

// A small object file: sections with relocations, and symbols.
class SmallObject {
public:
    static constexpr std::uint32_t kData = 0xC0000040, kCode = 0x60000020, kAlign2 = 0x00200000, kAlign4 = 0x00300000;
    static constexpr int kAddress = 6, kWithoutBase = 7;        // kinds of relocation
    static constexpr int kExternal = 2, kStatic = 3, kSection = 104;      // (the last: the section wherever it begins)

    int section(std::string name, Bytes bytes, std::uint32_t kind) {
        sections_.push_back({std::move(name), std::move(bytes), kind, {}});
        return static_cast<int>(sections_.size());
    }
    int symbol(std::string name, int section, int storage = kExternal) {
        symbols_.push_back({std::move(name), section, storage});
        return static_cast<int>(symbols_.size()) - 1;
    }
    void relocate(int section, std::uint32_t at, int symbol, int kind) { sections_[static_cast<std::size_t>(section) - 1].relocations.push_back({at, symbol, kind}); }

    // The names others see, for the library's index.
    std::vector<std::string> names() const {
        std::vector<std::string> out;
        for (const Symbol& s : symbols_)
            if (s.section > 0 && s.storage == kExternal) out.push_back(s.name);
        return out;
    }

    Bytes bytes() const {
        std::uint32_t at = 20 + 40 * static_cast<std::uint32_t>(sections_.size());
        std::uint32_t symbols = at;
        for (const Section& s : sections_) symbols += static_cast<std::uint32_t>(s.bytes.size() + 10 * s.relocations.size());
        Bytes out, names;
        put(out, 0x14C, 2);
        put(out, static_cast<std::uint32_t>(sections_.size()), 2);
        put(out, 0, 4);
        put(out, symbols, 4);
        put(out, static_cast<std::uint32_t>(symbols_.size()), 4);
        put(out, 0, 2);
        put(out, 0x100, 2);                 // for 32-bit machines
        for (const Section& s : sections_) {
            std::string name = s.name;
            name.resize(8);
            put(out, name);
            put(out, 0, 4);
            put(out, 0, 4);
            const auto size = static_cast<std::uint32_t>(s.bytes.size()), count = static_cast<std::uint32_t>(s.relocations.size());
            put(out, size, 4);
            put(out, at, 4);
            put(out, count != 0 ? at + size : 0, 4);
            put(out, 0, 4);
            put(out, count, 2);
            put(out, 0, 2);
            put(out, s.kind, 4);
            at += size + 10 * count;
        }
        for (const Section& s : sections_) {
            out.insert(out.end(), s.bytes.begin(), s.bytes.end());
            for (const Relocation& r : s.relocations) {
                put(out, r.at, 4);
                put(out, static_cast<std::uint32_t>(r.symbol), 4);
                put(out, static_cast<std::uint32_t>(r.kind), 2);
            }
        }
        for (const Symbol& s : symbols_) {
            if (s.name.size() <= 8) {
                std::string name = s.name;
                name.resize(8);
                put(out, name);
            } else {
                put(out, 0, 4);
                put(out, static_cast<std::uint32_t>(4 + names.size()), 4);
                put(names, s.name);
                names.push_back(0);
            }
            put(out, 0, 4);
            put(out, static_cast<std::uint32_t>(s.section), 2);
            put(out, 0, 2);
            put(out, static_cast<std::uint32_t>(s.storage), 1);
            put(out, 0, 1);
        }
        put(out, static_cast<std::uint32_t>(4 + names.size()), 4);
        out.insert(out.end(), names.begin(), names.end());
        return out;
    }

private:
    struct Relocation {
        std::uint32_t at;
        int symbol, kind;
    };
    struct Section {
        std::string name;
        Bytes bytes;
        std::uint32_t kind;
        std::vector<Relocation> relocations;
    };
    struct Symbol {
        std::string name;
        int section, storage;
    };
    std::vector<Section> sections_;
    std::vector<Symbol> symbols_;
};

Bytes text_bytes(std::string_view s) {
    Bytes out(s.begin(), s.end());
    out.push_back(0);
    if (out.size() % 2 != 0) out.push_back(0);
    return out;
}

// The table of what is taken from one DLL is put together from the parts of the library's members: .idata$2 its entry, $3 the end of
// the entries, $4 and $5 the two lists, $6 the names, $7 what ties a function to the entry.
// LINK 2.50's libraries and those of Visual C++ 4.0 name the entries differently, and both kinds in one program would make
// two ends of the table. LINK 2.50 also keeps parts of one name apart when their kinds differ: an entry of another kind than those of its
// own libraries comes behind the end, where Windows does not look.
struct TableNames {
    bool is_first = true;       // LINK 2.50's
    std::string of(const std::string& stem) const { return is_first ? stem + "_IMPORT_DESCRIPTOR" : "__IMPORT_DESCRIPTOR_" + stem; }
    std::string end() const { return is_first ? "NULL_IMPORT_DESCRIPTOR" : "__NULL_IMPORT_DESCRIPTOR"; }
    std::uint32_t kind() const { return SmallObject::kData | (is_first ? 8 : SmallObject::kAlign4); }        // (8: nothing is put between them)
};

SmallObject descriptor(const std::string& dll, const std::string& stem, TableNames names) {
    using O = SmallObject;
    O o;
    const int entry = o.section(".idata$2", Bytes(20), names.kind()), name = o.section(".idata$6", text_bytes(dll), O::kData | O::kAlign2);
    o.symbol(names.of(stem), entry);
    if (names.is_first) o.symbol(".idata$2", entry, O::kSection);        // (where LINK 2.50 lets the table begin)
    const int its_name = o.symbol(".idata$6", name, O::kStatic);
    const int lookup = o.symbol(".idata$4", 0, O::kSection), addresses = o.symbol(".idata$5", 0, O::kSection);
    o.symbol(names.end(), 0);
    o.symbol("\x7F" + stem + "_NULL_THUNK_DATA", 0);
    o.relocate(entry, 12, its_name, O::kWithoutBase);
    o.relocate(entry, 0, lookup, O::kWithoutBase);
    o.relocate(entry, 16, addresses, O::kWithoutBase);
    return o;
}
std::vector<std::uint8_t> object_of_constants(std::string_view text) {
    constexpr std::uint32_t kConstants = 0x40000040, kAlign16 = 0x00500000;
    SmallObject o;
    o.section(".rdata", Bytes(text.begin(), text.end()), kConstants | kAlign16);
    return o.bytes();
}

SmallObject last_descriptor(TableNames names) {
    SmallObject o;
    o.symbol(names.end(), o.section(".idata$3", Bytes(20), names.kind()));
    return o;
}
SmallObject end_of_lists(const std::string& stem) {
    SmallObject o;
    o.symbol("\x7F" + stem + "_NULL_THUNK_DATA", o.section(".idata$5", Bytes(4), SmallObject::kData | SmallObject::kAlign4));
    o.section(".idata$4", Bytes(4), SmallObject::kData | SmallObject::kAlign4);
    return o;
}
// By its name, or by its number when `external` is empty.
SmallObject imported(const std::string& symbol, const std::string& external, std::uint32_t number, const std::string& stem, TableNames names) {
    using O = SmallObject;
    O o;
    const int code = o.section(".text", {0xFF, 0x25, 0, 0, 0, 0}, O::kCode | O::kAlign2);
    Bytes entry_bytes;
    put(entry_bytes, external.empty() ? 0x80000000u | number : 0, 4);
    const int addresses = o.section(".idata$5", entry_bytes, O::kData | O::kAlign4), lookup = o.section(".idata$4", entry_bytes, O::kData | O::kAlign4);
    o.symbol(symbol, code);
    const int address = o.symbol("__imp_" + symbol, addresses), entry = o.symbol(names.of(stem), 0);
    o.relocate(code, 2, address, O::kAddress);
    if (!names.is_first) o.relocate(o.section(".idata$7", Bytes(4), O::kData | O::kAlign4), 0, entry, O::kWithoutBase);
    if (external.empty()) return o;
    Bytes hint(2);
    const Bytes text = text_bytes(external);
    hint.insert(hint.end(), text.begin(), text.end());
    const int its_name = o.symbol(".idata$6", o.section(".idata$6", hint, O::kData | O::kAlign2), O::kStatic);
    o.relocate(addresses, 0, its_name, O::kWithoutBase);
    o.relocate(lookup, 0, its_name, O::kWithoutBase);
    return o;
}

}  // namespace

// A definition file's DESCRIPTION: what stands between the first ' and the last, or all of the line up to a comment, " with it.
std::string description_of(std::string_view definitions) {
    std::string out;
    while (!definitions.empty()) {
        const std::size_t end = std::min(definitions.find('\n'), definitions.size());
        std::string_view line = definitions.substr(0, end);
        definitions.remove_prefix(std::min(end + 1, definitions.size()));
        if (line.ends_with('\r')) line.remove_suffix(1);
        constexpr std::string_view kSpace = " \t", kWord = "description";
        const auto skip_space = [&] { line.remove_prefix(std::min(line.find_first_not_of(kSpace), line.size())); };
        skip_space();
        if (lower_case(line.substr(0, kWord.size())) != kWord) continue;
        line.remove_prefix(kWord.size());
        if (!line.empty() && kSpace.find(line[0]) == std::string_view::npos && line[0] != '\'' && line[0] != '"') continue;
        skip_space();
        if (line.starts_with('\'') && line.rfind('\'') != 0) out = line.substr(1, line.rfind('\'') - 1);
        else out = line.substr(0, line.find(';'));
    }
    return out;
}

std::vector<std::vector<std::string>> lines_of_definitions(std::string_view text) {
    std::vector<std::vector<std::string>> lines(1);
    std::string word;
    bool has_word = false, joins = false;
    char mark = 0;
    const auto end_word = [&] {
        if (!has_word) return;
        if (joins && !lines.back().empty()) lines.back().back() += word;
        else lines.back().push_back(word);
        joins = has_word = false;
        word.clear();
    };
    bool is_comment = false;
    text = text.substr(0, text.find('\x1A'));       // (the end of a file, as DOS's editors wrote it)
    for (const char c : std::string(text) + "\n") {
        if (c == '\n') {
            end_word();
            lines.emplace_back();
            is_comment = joins = false;
            mark = 0;
        } else if (is_comment || c == '\r') {
            continue;
        } else if (mark != 0) {
            if (c == mark) mark = 0;
            else word += c;
        } else if (c == '"' || c == '\'') {
            mark = c;
            has_word = true;
        } else if (c == ';') {
            is_comment = true;
        } else if (c == '=') {
            end_word();
            if (lines.back().empty()) continue;
            lines.back().back() += '=';
            joins = true;
        } else if (std::isspace(static_cast<unsigned char>(c)) != 0 || c == ',') {
            end_word();
        } else {
            word += c;
            has_word = true;
        }
    }
    return lines;
}

LinkPlan plan_link(const CommandLine& command, const std::vector<std::string>& objects, const std::vector<std::string>& folders, const ReadFile& read) { return Planning(command, read).run(objects, folders); }

std::vector<std::uint8_t> import_library(std::string_view list, int version) {
    const TableNames table{version < 1000};
    std::vector<ArchiveMember> members;
    std::string dll;
    const auto add = [&](const SmallObject& o) { members.push_back({dll, o.bytes(), o.names()}); };
    while (!list.empty()) {
        const std::size_t end = std::min(list.find('\n'), list.size());
        const std::string_view line = list.substr(0, end);
        list.remove_prefix(std::min(end + 1, list.size()));
        std::vector<std::string> parts;         // those between ' and '
        for (std::size_t at = line.find('\''); at != std::string_view::npos;) {
            const std::size_t close = line.find('\'', at + 1);
            if (close == std::string_view::npos) break;
            parts.emplace_back(line.substr(at + 1, close - at - 1));
            at = line.find('\'', close + 1);
        }
        if (parts.size() != 2 && parts.size() != 3) continue;
        const std::string stem = base_name(parts[1]);
        if (dll.empty()) {
            dll = parts[1];
            add(descriptor(dll, stem, table));
            add(last_descriptor(table));
            add(end_of_lists(stem));
        }
        const std::string_view number = line.substr(std::min(line.rfind('.'), line.size() - 1) + 1);
        add(imported(parts[0], parts.size() == 3 ? parts[2] : "", parts.size() == 3 ? 0 : number_of(number.substr(0, number.find('\r'))).value_or(0), stem, table));
    }
    return members.empty() ? std::vector<std::uint8_t>() : make_archive(members);
}

}  // namespace cb::build::front
