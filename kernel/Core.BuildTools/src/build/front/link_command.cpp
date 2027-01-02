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

#include "build/front/dll_definitions.hpp"
#include "build/front/link_exports.hpp"
#include "build/front/link_line.hpp"
#include "build/front/object_writer.hpp"
#include "build/switch_word.hpp"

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
        for (const std::string& a : command_.link.arguments)
            if (!a.empty() && !is_switch_word(a) && lower_case(extension(a)) == ".exp") objects_.push_back(a);
        take_exports_file();
        for (const std::string& a : command_.link.arguments)
            if (std::ranges::find(objects_, a) == objects_.end() && a != out_.used_exports) argument(a);
        std::set<std::string> seen;
        std::erase_if(objects_, [&](const std::string& o) {
            const bool again = !seen.insert(lower_case(o)).second;
            if (again) out_.warnings.push_back(o + " : warning LNK4042: object specified more than once; extras ignored");
            return again;
        });
        if (definitions_.empty()) definitions_ = command_.link.definitions;
        if (!out_.used_exports.empty()) {
            if (!definitions_.empty()) warning(4052, "using .EXP file; ignoring .DEF file \"" + definitions_ + "\"");
            const auto says_exports = [&](const std::string& o) { return exports_something(read_(o).value_or("")); };
            if (!definitions_.empty() || !exports_.empty() || std::ranges::any_of(objects_, says_exports)) warning(4077, "exports file \"" + out_.used_exports + "\" used; ignoring other export specifications");
            definitions_.clear();
        }
        if (!definitions_.empty()) {
            const std::size_t before = out_.said.size();
            read_definitions();
            if (out_.said.size() != before) error(1141, "failure during build of exports file");
        }
        if (begins_with_resources_ && !has_machine_) warning(4068, "/MACHINE not specified; defaulting to IX86");
        look_at_objects();
        if (out_.used_exports.empty()) find_exports();
        if (objects_.empty() && !is_library_) error(1561, "entry point must be defined");       // (a DLL may have resources only)
        names();
        if (is_driver_) return plan_driver(folders);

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
        d.push_back("disable 2");       // (a function of the library that its import library also has)
        const bool is_first = command_.target.version < 1000;     // (the numbers of LINK 2.50, Visual C++ 2.0's; 4.0's was not there to be asked)
        if (version_.empty()) version_ = subsystem_ == "posix" ? "19.90" : is_first && subsystem_ == "native" ? "1.0" : is_first ? "3.10" : "4.0";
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
        for (const auto& [from, to] : merged_) d.push_back("option mergesection=" + in_marks(from + ":" + to));
        for (const std::string& c : comments_) d.push_back("option headercomment=" + in_marks(c));
        add_files(d, folders);
        out_.directives = std::move(d);
        return std::move(out_);
    }

private:
    void add_files(std::vector<std::string>& d, const std::vector<std::string>& folders) {
        d.insert(d.end(), more_.begin(), more_.end());
        for (const std::string& name : first_) d.push_back("option firstcomdat=" + in_marks(name));
        if (!stub_.empty()) d.push_back("option stub=" + in_marks(stub_) + ", stubverbatim");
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
    }

    // A driver for Windows 3.x and 95 (/VXD): a linear executable (LE), without a place to start and without an import library.
    std::string entry_of_driver() const {
        for (const std::string& o : objects_)
            for (const std::string& n : defined_names(read_(o).value_or("")))
                if (is_entry(n)) return n;
        return entry_;
    }
    LinkPlan plan_driver(const std::vector<std::string>& folders) {
        std::vector<std::string> d;
        d.push_back("option quiet, caseexact");
        d.push_back("format windows vxd" + driver_kind_);
        d.push_back("option likelink32");
        d.push_back("option onedefinition");
        if (leaves_out_.value_or(!is_debugged_ && !is_incremental_)) d.push_back("option unusedcomdats");
        d.push_back("segment type code loadoncall");
        d.push_back("segment type data loadoncall");
        if (!description_.empty()) d.push_back("option description " + in_marks(std::exchange(description_, {}).c_str()));
        d.push_back(takes_two_ ? "option redefsok" : "option noredefsok");
        d.push_back("name " + in_marks(out_.program));
        if (command_.link.map || map_) d.push_back("option map=" + in_marks(map_name()));
        for (const auto& [from, to] : merged_) d.push_back("option mergesection=" + in_marks(from + ":" + to));
        if (!entry_.empty()) d.push_back("option start=" + in_marks(entry_of_driver()));
        out_.import_library.clear();
        out_.import_list.clear();
        if (!out_.differs.empty()) out_.warnings.push_back(std::exchange(out_.differs, {}));
        add_files(d, folders);
        out_.directives = std::move(d);
        return std::move(out_);
    }

    // A .exp file among the objects says all the exports and, for the program, what stood in the definition file it was made from.
    void take_exports_file() {
        for (auto o = objects_.begin(); o != objects_.end();) {
            const auto bytes = read_(*o);
            const auto exports = bytes ? read_exports_object(*bytes) : std::nullopt;
            if (!exports) {
                ++o;
                continue;
            }
            if (!out_.used_exports.empty()) {
                error(2005, base_name(exports->dll) + "_EXPORTS already defined in " + out_.used_exports, *o);
                return error(1169, "one or more multiply defined symbols found", out_.program.empty() ? exports->dll : out_.program);
            }
            out_.used_exports = *o;
            description_ = exports->description;
            for (const std::string& word : words_of(exports->for_linker)) {
                constexpr std::string_view kProgram = "-out:", kVersion = "-version:";
                const std::string lower = lower_case(word);
                if (lower.starts_with(kProgram)) out_.exports.dll = word.substr(kProgram.size());
                else if (lower.starts_with(kVersion)) argument("-version:" + in_tens(std::string_view(word).substr(kVersion.size())));
                else argument(word);
            }
            more_.push_back("option modname=" + in_marks(exports->dll));
            for (const Export& e : exports->all) more_.push_back(export_directive(e));
            more_.push_back("option noobjectexports");
            o = objects_.erase(o);
        }
    }
    // 0x1.0x14 is 1.20
    static std::string in_tens(std::string_view version) {
        std::string out;
        while (!version.empty()) {
            const std::size_t dot = std::min(version.find('.'), version.size());
            out += (out.empty() ? "" : ".") + std::to_string(number_of(version.substr(0, dot)).value_or(0));
            version.remove_prefix(std::min(dot + 1, version.size()));
        }
        return out;
    }

    // /ORDER:@FILE: a line for each function, by its name in C or its whole one in C++; what is behind it does not count. A second file is taken instead of the first.
    void read_order(const std::string& name) {
        const auto text = read_(name);
        if (!text) return error(1104, "cannot open file \"" + name + "\"");
        out_.order_file = name;
        first_.clear();
        std::string_view rest = *text;
        while (!rest.empty()) {
            std::string_view line = rest.substr(0, rest.find('\n'));
            rest.remove_prefix(std::min(line.size() + 1, rest.size()));
            constexpr std::string_view kSpace = " \t\r";
            line.remove_prefix(std::min(line.find_first_not_of(kSpace), line.size()));
            line = line.substr(0, line.find_first_of(" \t\r;"));
            if (!line.empty()) first_.push_back(line.starts_with('?') || line.starts_with('@') ? std::string(line) : "_" + std::string(line));
        }
    }

    // A program for MS-DOS that stands in front: one with the header of new ones (its relocations are behind it).
    void take_stub(const std::string& name) {
        constexpr std::size_t kHeader = 0x40, kRelocations = 0x18;
        const auto bytes = read_(name);
        if (!bytes) return error(1104, "cannot open file \"" + name + "\"");
        if (bytes->size() < kHeader || !bytes->starts_with("MZ") || number_at(*bytes, kRelocations, 2) < kHeader) return error(1132, "invalid format for MS-DOS stub file \"" + name + "\"");
        stub_ = name;
    }

    // FROM=TO
    void merge(const std::string& names, const std::string& option) {
        const std::size_t equals = names.find('=');
        if (equals == std::string::npos || equals == 0 || equals + 1 == names.size()) return error(1117, "syntax error in option \"" + option + "\"");
        const std::string from = names.substr(0, equals), to = names.substr(equals + 1);
        // (these are the linker's own: there is nothing of the objects in them)
        static const std::set<std::string> kMade = {".idata", ".edata", ".reloc", ".rsrc"};
        if (kMade.contains(from) || kMade.contains(to)) return error(1117, "option \"" + option + "\" is not supported");
        if (from != to) merged_[from] = to;
    }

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
        else if (e == ".res" && resources_.empty()) resources_ = name, begins_with_resources_ = objects_.empty();
        else if (e == ".res" && resources_ == name) out_.warnings.push_back(name + " : warning LNK4042: object specified more than once; extras ignored");
        else if (e == ".res") out_.warnings.push_back(name + " : warning LNK4059: " + resources_ + " already specified; additional resource file ignored");
        else objects_.push_back(name);
    }

    // One option of Microsoft's LINK.
    void argument(const std::string& a) {
        if (a.empty()) return;
        if (!is_switch_word(a)) return file(a);
        const std::size_t colon = std::min(a.find(':'), a.size());
        const std::string name = lower_case(std::string_view(a).substr(1, colon - 1)), value = colon < a.size() ? a.substr(colon + 1) : "";
        const auto number = [&](std::string_view s) {
            const auto n = number_of(s);
            if (!n) error(1147, "invalid number specified with option \"" + a + "\"");
            return n.value_or(0);
        };
        const auto wrong = [&] { error(1117, "syntax error in option \"" + a.substr(1) + "\""); };
        const auto has_value = [&] {
            if (value.empty()) error(1146, "no argument specified with option \"" + a + "\"");
            return !value.empty();
        };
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
            has_machine_ = true;
            if (m == "mips" || m == "m68k") error(1117, "option \"" + a.substr(1) + "\" is not supported");
            else if (m != "ix86" && m != "i386" && m != "x86") warning(4012, "invalid value \"" + value + "\", must be IX86, MIPS, or M68K; option ignored");
        } else if (name == "incremental") {
            const std::string which = lower_case(value);
            if (!which.empty() && which != "yes" && which != "no") return wrong();
            is_incremental_ = which != "no";       // (nothing is left out then, and that is all of it here)
        } else if (name == "release") {
            option("checksum");
        } else if (name == "comment") {
            if (has_value()) comments_.push_back(value);
        } else if (name == "exetype") {
            const std::string kind = lower_case(value);
            if (!has_value()) return;
            if (kind != "dev386" && kind != "dynamic") return wrong();
            driver_kind_ = kind == "dynamic" ? " dynamic" : "";
        } else if (name == "merge") {
            merge(value, a.substr(1));
        } else if (name == "order" && value.starts_with('@')) {
            read_order(value.substr(1));
        } else if (name == "stub" && colon < a.size()) {
            if (value.empty()) wrong();
            else take_stub(value);
        } else if (name == "vxd" && colon < a.size()) {
            warning(4056, "extra arguments ignored for option \"" + a + "\"");
        } else if (name == "vxd") {
            is_driver_ = true;
        } else if (static const std::set<std::string> kNotYet = {"mac", "macdata", "macres", "profile"}; kNotYet.contains(name)) {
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
        if (subsystem_ != "posix" && subsystem_ != "console" && subsystem_ != "windows" && subsystem_ != "native") {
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
        bool is_private = false, has_name = true, is_data = false, is_constant = false;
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
            else if (w == "data") is_data = true;
            else if (w == "constant") is_constant = true;
            else if (w != "residentname" && !w.empty()) error(1122, "invalid keyword \"" + words[i] + "\"", definitions_.empty() ? "LINK" : definitions_);
        }
        exports_.push_back({name, ordinal, internal, std::string(has_name ? "" : " noname") + (is_private ? " private" : "") + (is_data ? " data" : "") + (is_constant ? " constant" : "")});
        has_exports_ = true;
    }

    // An export's name is the source's: the objects have it as C or C++ writes it. A function of C goes ahead of C++'s; two of C++ are one too many.
    void find_exports() {
        std::map<std::string, std::string> all;         // who defines a name: the first object
        for (const std::string& o : objects_)
            for (const std::string& n : defined_names(read_(o).value_or(""))) all.try_emplace(n, o);
        bool is_clear = true;
        std::map<std::string, std::string> numbered;
        for (const Wanted& e : exports_) {
            if (e.ordinal.empty() || numbered.try_emplace(e.ordinal, e.name).first->second == e.name) continue;
            error(1121, "duplicate ordinal number \"" + e.ordinal.substr(1) + "\"", definitions_);
            return error(1141, "failure during build of exports file");
        }
        for (Wanted& e : exports_) {
            const std::string& wanted = e.internal.empty() ? e.name : e.internal;
            const bool is_passed_on = !wanted.starts_with('?') && wanted.find('.') != std::string::npos;        // OTHER.name
            if (!wanted.empty() && !is_passed_on && !all.contains(wanted)) {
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
        has_exports_ = out_.has_definitions = true;                         // (also when it names none, and for a program: LINK 2.50)
        description_ = description_of(*text);
        out_.exports = read_dll_definitions(*text, definitions_).dll;       // (what goes on to the .exp file)
        out_.exports.all.clear();
        if (is_driver_ && !out_.exports.dll.empty()) out_.exports.dll = base_name(out_.exports.dll) + ".386";
        std::string part;
        for (std::vector<std::string>& l : lines_of_definitions(*text)) {
            if (l.empty()) continue;
            const std::string first = lower_case(l[0]);
            static const std::set<std::string> kParts = {"name", "library", "description", "stacksize", "heapsize", "exports", "sections", "segments", "imports", "version", "exetype", "code", "data", "stub", "subsystem", "protmode"};
            if (is_driver_ && first == "vxd") {
                l.erase(l.begin());
                if (!l.empty()) out_.exports.dll = l[0] + ".386";
                if (l.size() > 1 && lower_case(l[1]) == "dynamic") driver_kind_ = " dynamic";
                continue;
            }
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
                const char* const ending = is_library_ ? ".dll" : ".exe";       // (as /DLL was given or not)
                if (part == "library") is_library_ = true;
                for (const std::string& w : l) {
                    if (is_driver_) continue;
                    if (lower_case(w).starts_with("base=")) {
                        base_ = number_of(std::string_view(w).substr(5));
                        continue;
                    }
                    names_module_ = true;
                    if (part == "library" && extension(w).empty()) usual_ending_ = ending;
                }
            } else if (part == "stacksize" || part == "heapsize") {
                sizes(part == "stacksize" ? "stack" : "heapsize", part == "stacksize" ? "stack" : "heap", l.size() > 1 ? l[0] + "," + l[1] : l[0]);
            } else if (part == "version") {
                option("version=" + l[0]);
            } else if (part == "description") {
                // (description_of)
            } else if (part == "subsystem") {
                subsystem(l[0]);
            } else if (is_driver_ && (part == "sections" || part == "segments")) {
                put_segment_of_driver(l);
            } else if (is_driver_ && part == "exetype") {
                if (lower_case(l[0]) == "dev386") driver_kind_.clear();
                else warning(4017, "EXETYPE statement not supported; ignored", definitions_);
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

    // NAME CLASS 'CLASS' PRELOAD ...: the segments of one class and one kind become one object of the file.
    void put_segment_of_driver(const std::vector<std::string>& words) {
        const bool has_class = words.size() > 2 && lower_case(words[1]) == "class";
        std::string kind, letters;
        for (std::size_t i = has_class ? 3 : 1; i < words.size(); ++i) {
            static const std::map<std::string, std::string> kKinds = {{"preload", " preload"}, {"discardable", " discardable"}, {"resident", " resident"}, {"shared", " shared"}};
            const auto known = kKinds.find(lower_case(words[i]));
            if (known == kKinds.end() || kind.find(known->second) != std::string::npos) continue;
            kind += known->second;
            letters += known->first[0];
        }
        if (!has_class && kind.empty()) return;
        const std::string its_class = has_class ? words[2] : "vxd" + letters;
        const auto [part, is_new] = parts_of_driver_.try_emplace(its_class + kind);
        if (is_new) {
            const auto same = std::ranges::count_if(parts_of_driver_, [&](const auto& p) { return p.second == its_class || p.second.starts_with(its_class + "."); });
            part->second = same == 0 ? its_class : its_class + "." + std::to_string(same);
        }
        merged_.try_emplace(words[0], part->second);
        if (!kind.empty()) more_.push_back("segment " + in_marks(words[0]) + kind);
    }

    // The program's name, and those beside it.
    void names() {
        std::string name = !program_.empty() ? program_ : command_.link.program;
        // (LIBRARY without an ending: that of the program's file, whatever it is; NAME without one: .EXE)
        if (!usual_ending_.empty()) out_.exports.dll = base_name(out_.exports.dll) + (extension(name).empty() ? usual_ending_ : std::string(extension(name)));
        if (names_module_) option("modname=" + in_marks(out_.exports.dll));
        const char* const ending = is_library_ ? ".dll" : ".exe";
        const std::string first = begins_with_resources_ || objects_.empty() ? resources_ : objects_[0];           // (no library)
        if (name.empty() && !command_.link.is_called_itself && !objects_.empty()) name = base_name(objects_[0]) + ending;       // (CL gives LINK the first file's name, whatever the definitions say)
        const std::string& said = out_.exports.dll;            // (in the definitions or in the .exp file)
        const auto file_of = [](const std::string& path) { return lower_case(std::string_view(path).substr(path.find_last_of("/\\:") + 1)); };
        const bool is_other = !said.empty() && !name.empty() && file_of(name) != file_of(said);
        std::string beside = name;         // what the names of the other files are made of
        if (name.empty() && !said.empty()) {
            if (!first.empty()) beside = base_name(first);
            name = said;
        } else if (name.empty() || name.ends_with('/') || name.ends_with('\\')) {
            if (first.empty()) return;
            name += base_name(first);
            name += ending;
        } else if (extension(name).empty()) {
            name += ending;
        }
        out_.program = name;
        if (beside.empty() || beside.ends_with('/') || beside.ends_with('\\')) beside = name;
        const auto stem_of = [](const std::string& path) { return path.substr(0, path.size() - extension(path).size()); };
        if (out_.exports.dll.empty()) out_.exports.dll = name.substr(name.find_last_of("/\\:") + 1);
        if (!out_.used_exports.empty()) {
            if (is_other) out_.warnings.insert(out_.warnings.begin(), out_.used_exports + " : warning LNK4070: /OUT:" + said + " directive in .EXP differs from output filename \"" + name + "\"; ignoring directive");
            out_.import_library.clear();
            return;
        }
        if (out_.import_library.empty() && (is_library_ || has_exports_)) out_.import_library = stem_of(beside) + ".lib";
        if (out_.import_library.empty()) return;
        out_.exports_file = stem_of(out_.import_library) + ".exp";
        out_.import_list = stem_of(name) + ".imp";
        if (is_other) out_.differs = file_of(out_.exports_file) + " : warning LNK4070: /OUT:" + said + " directive in .EXP differs from output filename \"" + name + "\"; ignoring directive";
    }

    std::string map_name() const {
        const std::string given = map_ && !map_->empty() ? *map_ : command_.link.map.value_or("");
        if (given.empty()) return out_.program.substr(0, out_.program.size() - extension(out_.program).size()) + ".map";
        return extension(given).empty() ? given + ".map" : given;
    }

    // Where it starts: the library's function for the program's kind, which the program's own function tells.
    bool is_entry(const std::string& name) const { return name == entry_ || name == "_" + entry_ || (name.starts_with("_" + entry_ + "@") && name.find('@', entry_.size() + 2) == std::string::npos); }
    std::string entry() {
        std::string own;
        bool are_all_there = !objects_.empty();
        // (what the command says goes before the objects, and they before its /NOENTRY)
        for (auto o = objects_.begin(); entry_.empty() && o != objects_.end(); ++o) entry_ = entry_of_object(read_(*o).value_or(""));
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
                    if (is_entry(n)) return with_subsystem(n, own);
        }
        if (!has_entry_ && entry_.empty() && is_library_) return with_subsystem("", own);        // (LINK does not hear /NOENTRY for a program)
        if (!entry_.empty()) return with_subsystem("_" + entry_, own);
        if (is_library_) return with_subsystem("__DllMainCRTStartup@12", own);
        if (subsystem_ == "native") return "_NtProcessStartup";
        if (subsystem_ == "posix") return "___PosixProcessStartup";
        // (without /SUBSYSTEM an object tells it, no library)
        if (own.empty() && subsystem_.empty() && are_all_there) error(1561, "entry point must be defined");
        if (own.empty()) own = subsystem_ == "windows" ? "_WinMainCRTStartup" : "_mainCRTStartup";      // (from a library; or the linker says that it is missing)
        return with_subsystem(own, own);
    }
    std::string with_subsystem(std::string start, const std::string& own) {
        if (subsystem_.empty()) subsystem_ = is_library_ || own.find("WinMain") != std::string::npos ? "windows" : "console";
        return start;
    }

    struct Wanted {
        std::string name, ordinal, internal, marks;
    };

    const CommandLine& command_;
    const ReadFile& read_;
    std::vector<Wanted> exports_;
    LinkPlan out_;
    std::vector<std::string> objects_, libraries_, more_;
    std::string program_, definitions_, resources_, entry_, subsystem_, version_, description_, stub_;
    std::vector<std::string> comments_, first_;     // /COMMENT, /ORDER
    std::map<std::string, std::string> merged_;     // /MERGE
    std::optional<std::string> map_;
    std::optional<std::uint32_t> base_;
    std::optional<bool> leaves_out_;                // what nothing refers to; /DEBUG and /INCREMENTAL:YES keep it unless /OPT:REF is said
    bool is_incremental_ = false;
    bool is_debugged_ = false, has_code_view_ = true, takes_two_ = false;
    std::string usual_ending_;               // of the name that LIBRARY gives without one
    bool names_module_ = false;              // the definitions say the program's name
    bool is_library_ = false, has_entry_ = true, has_exports_ = false;
    bool is_driver_ = false;
    bool has_machine_ = false, begins_with_resources_ = false;     // resources came before any object, and those do not say the machine
    std::string driver_kind_ = " static";           // nothing: a device of Windows 3.x (/EXETYPE:DEV386)
    std::map<std::string, std::string> parts_of_driver_;        // class and kind of its segments, and the section they are put in
};

std::vector<std::uint8_t> object_of_constants(std::string_view text) {
    constexpr std::uint32_t kAlign16 = 0x00500000;
    ObjectWriter o;
    o.section(".rdata", {text.begin(), text.end()}, ObjectWriter::kConstants | kAlign16);
    return o.bytes();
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

}  // namespace cb::build::front
