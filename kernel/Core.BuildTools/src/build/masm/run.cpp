#include "build/masm/run.hpp"

#include <algorithm>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <format>
#include <optional>
#include <span>
#include <string_view>
#include <system_error>
#include <utility>

#include "build/masm/assembler.hpp"
#include "build/switch_word.hpp"
#include "build/tool_files.hpp"
#include "build/tool_folder.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/sys.hpp"

namespace cb::build::own_masm {

namespace {

// What each number means, in our own words; {} is the name or the word it is about.
constexpr std::pair<int, std::string_view> kTexts[] = {
    {1000, "cannot open file : {}"},
    {1004, "out of memory"},
    {1007, "nesting level too deep"},
    {1008, "unmatched macro nesting"},
    {1010, "unmatched block nesting : {}"},
    {1011, "directive must be in control block : {}"},
    {2005, "symbol redefinition : {}"},
    {2006, "undefined symbol : {}"},
    {2008, "syntax error : {}"},
    {2009, "syntax error in expression"},
    {2012, "PROC, MACRO, or macro repeat directive must precede LOCAL"},
    {2013, "cannot override the segment this instruction needs"},
    {2014, "cannot define as public or external : {}"},
    {2015, "segment attribute cannot change : {}"},
    {2016, "PTR needs a type before it"},
    {2022, "instruction operands must be the same size"},
    {2023, "instruction operand must have size"},
    {2025, "operand must be a relocatable expression"},
    {2026, "constant expected"},
    {2029, "multiple base registers not allowed"},
    {2030, "multiple index registers not allowed"},
    {2031, "must be index or base register"},
    {2032, "invalid use of register"},
    {2034, "must be in segment block"},
    {2036, "too many initial values for structure : {}"},
    {2045, "missing angle bracket or brace in literal"},
    {2046, "missing single or double quotation mark in string"},
    {2047, "empty string"},
    {2048, "nondigit in number"},
    {2050, "real or BCD number not allowed"},
    {2051, "text item required"},
    {2055, "comments between arguments not allowed"},
    {2056, "register cannot be used here"},
    {2057, "location counter label expected"},
    {2058, "no segment of this kind"},
    {2059, "too many arguments"},
    {2060, "type is wrong size for register"},
    {2062, "invalid condition for .UNTILCXZ"},
    {2063, "ALIGN needs a power of 2 : {}"},
    {2066, "invalid number of repetitions"},
    {2070, "invalid instruction operands"},
    {2071, "initializer or operand too large for specified size"},
    {2074, "cannot reach this address through the segment registers"},
    {2075, "jump destination too far : by {} byte(s)"},
    {2081, "missing operand after unary operator"},
    {2082, "must be public or external : {}"},
    {2083, "invalid scale value"},
    {2084, "constant value too large"},
    {2085, "instruction or register not accepted in current CPU mode"},
    {2087, "instruction form requires 80386/486"},
    {2088, "END directive required at end of file"},
    {2089, "too many bits in RECORD : {}"},
    {2091, "index value past end of string"},
    {2094, "operand must be relocatable"},
    {2098, "invalid operand for OFFSET"},
    {2101, "cannot add two relocatable labels"},
    {2103, "segment exceeds 64K limit : {}"},
    {2104, "invalid real number : {}"},
    {2105, "invalid ORG"},
    {2113, "assumed value cannot be reached"},
    {2114, "INVOKE argument type mismatch : argument : {}"},
    {2123, "text or loop too long"},
    {2125, "missing argument of a macro : {}"},
    {2136, "invalid model"},
    {2137, "too few or too many arguments to INVOKE"},
    {2141, "too many operands"},
    {2142, ".ELSE after .ELSE"},
    {2143, "expected data label"},
    {2144, "cannot nest procedures"},
    {2148, "invalid symbol type in expression : {}"},
    {2150, "a word register cannot stand here"},
    {2151, "invalid distance"},
    {2152, "wrong registers of the coprocessor"},
    {2145, "EXPORT must be FAR : {}"},
    {2154, "syntax error in control-flow directive"},
    {2157, "missing right parenthesis"},
    {2164, "structure value must be in brackets"},
    {2172, "too few bits in RECORD : {}"},
    {2189, "the segment is aligned less than that : {}"},
    {2190, "INVOKE requires prototype for procedure : {}"},
    {2199, "not supported in this object format : {}"},
    {2203, "cannot declare scoped code label as PUBLIC : {}"},
    {2214, "GROUP is not allowed with /coff"},
    {4006, "too many arguments in macro call"},
    {4022, "with /coff the place where the program starts needs a name that begins with _ : {}"},
};

std::string text_of(const Message& m) {
    const auto known = std::ranges::find(kTexts, m.number, &std::pair<int, std::string_view>::first);
    if (known == std::ranges::end(kTexts)) return m.text;       // (.ERR, and those that say it all themselves)
    std::string out(known->second);
    const std::size_t at = out.find("{}");
    if (at == std::string::npos) return m.text.empty() ? out : out + " : " + m.text;
    if (!m.text.empty()) return out.replace(at, 2, m.text);
    const std::size_t colon = out.rfind(" : ", at);
    return out.substr(0, colon != std::string::npos ? colon : at);
}

std::optional<std::string> read_file(const std::string& name) {
    const std::string whole = tool_folder::resolve(name.c_str());
    if (const std::string_view* const given = tool_files::find(whole)) return std::string(*given);
    try {
        return fs::read_text(fs::from_text(whole));
    } catch (const Error&) {
        return std::nullopt;
    }
}

bool write_file(const std::string& name, std::span<const std::uint8_t> bytes) {
    const std::string whole = tool_folder::resolve(name.c_str());
    if (tool_files::Table* const table = tool_files::slot(); table != nullptr && table->keeps_made) {
        table->made[whole] = std::string(bytes.begin(), bytes.end());
        return true;
    }
    try {
        fs::write_file(fs::from_text(whole), bytes);
        return true;
    } catch (const Error&) {
        return false;
    }
}

std::string full_name(const std::string& name) {
    std::error_code ec;
    const std::filesystem::path whole = std::filesystem::absolute(tool_folder::resolve(name.c_str()), ec);
    return ec ? name : whole.lexically_normal().make_preferred().string();
}

// When it was changed last, as DOS writes a date and a time.
std::uint32_t changed_at(const std::string& name) {
    std::error_code ec;
    const std::int64_t when = fs::kept_time(fs::last_write_time(fs::from_text(tool_folder::resolve(name.c_str())), ec));
    const std::optional<std::tm> t = sys::try_utc_tm(static_cast<std::time_t>(when / 10'000'000));
    if (!t) return 0;
    const auto date = static_cast<std::uint16_t>((t->tm_year - 80) << 9 | (t->tm_mon + 1) << 5 | t->tm_mday);
    return std::uint32_t{date} << 16 | static_cast<std::uint32_t>(t->tm_hour << 11 | t->tm_min << 5 | t->tm_sec / 2);
}

struct Plan {
    Settings settings;
    std::vector<std::string> sources;
    std::string object, listing;            // /Fo, /Fl
    std::string warnings;
    bool lists_first_pass = false, lists_times = false;     // /Sf, /Sc
    bool is_for_builds = false, only_checks = false, is_compile_only = false, is_quiet = false, warnings_are_errors = false, ignores_include = false;
    std::string refusal;
};

std::vector<std::string> split_at_blanks(std::string_view text) {
    std::vector<std::string> out;
    for (std::size_t i = 0; i < text.size();) {
        while (i < text.size() && is_blank(text[i])) ++i;
        std::string one;
        for (bool is_quoted = false; i < text.size() && (is_quoted || !is_blank(text[i])); ++i) {
            if (text[i] == '"') is_quoted = !is_quoted;
            else one += text[i];
        }
        if (!one.empty()) out.push_back(std::move(one));
    }
    return out;
}

Plan plan_of(std::vector<std::string> arguments) {
    Plan plan;
    Settings& s = plan.settings;
    const auto refuse = [&](const std::string& what) {
        if (plan.refusal.empty()) plan.refusal = what;
    };
    plan.is_for_builds = std::ranges::any_of(arguments, [](const std::string& a) { return a.starts_with("-fo=") || a == "-q" || a.starts_with("-zq") || a.starts_with("-zcm"); });
    if (plan.is_for_builds) {
        plan.is_compile_only = true;
        s.letters = Settings::Case::Keep;
        s.is_for_builds = true;
    }
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        const std::string& a = arguments[i];
        if (a.empty()) continue;
        if (!is_switch_word(a)) {
            plan.sources.push_back(a);
            continue;
        }
        const std::string_view o = std::string_view(a).substr(1);
        // The value of a switch: joined to it, or the next word.
        const auto value = [&](std::size_t from) {
            if (o.size() > from) return std::string(o.substr(from));
            return i + 1 < arguments.size() ? arguments[++i] : std::string();
        };
        if (plan.is_for_builds) {
            if (o.starts_with("fo=")) plan.object = o.substr(3);
            else if (o.starts_with("i=")) s.include_folders.emplace_back(o.substr(2));
            else if (o.starts_with("d") && o.size() > 1) {
                const std::size_t equals = o.find('=');
                s.definitions.emplace_back(o.substr(1, equals - 1), equals == std::string_view::npos ? "" : o.substr(equals + 1));
            } else if (o == "cx") s.letters = Settings::Case::KeepOutside;       // (names are the same whatever their case, as for drivers' include files)
            else if (o == "noscoped") s.is_scoped = false;
            else if (o != "zq" && o != "q" && !o.starts_with("zcm") && !o.starts_with("w")) {
                refuse(a);
            }
            continue;
        }
        if (o == "c") plan.is_compile_only = true;
        else if (o == "nologo") plan.is_quiet = true;
        else if (o.starts_with("Fo")) plan.object = o.size() > 2 ? std::string(o.substr(2)) : value(2);
        else if (o.starts_with("Fl")) {
            s.listing.is_made = true;
            plan.listing = o.substr(2);
        } else if (o == "FPi") s.is_emulated = true;
        else if (o.starts_with("D")) {
            const std::string one = value(1);
            const std::size_t equals = one.find('=');
            s.definitions.emplace_back(one.substr(0, equals), equals == std::string::npos ? "" : one.substr(equals + 1));
        } else if (o.starts_with("I")) s.include_folders.push_back(value(1));
        else if (o == "Cu" || o == "Cx" || o == "Cp") {
            s.letters = o == "Cu" ? Settings::Case::Capitals : o == "Cx" ? Settings::Case::KeepOutside : Settings::Case::Keep;
            s.are_letters_said = true;
        }
        else if (o == "Gd") s.language = Convention::C;
        else if (o == "Gc") s.language = Convention::Pascal;
        else if (o == "Gz") s.language = Convention::StdCall;
        else if (o == "Zd") s.has_lines = true;
        else if (o == "Zi") s.has_lines = s.has_types = true;
        else if (o == "Zf") s.makes_all_public = true;
        else if (o == "Zm") s.is_510 = true;
        else if (o == "Zs") plan.only_checks = true;
        else if (o.starts_with("Zp")) {
            const auto n = o.size() == 2 ? std::optional<std::int64_t>(1) : number_of(std::string(o.substr(2)), 10);
            if (!n || (*n != 1 && *n != 2 && *n != 4 && *n != 8 && *n != 16)) refuse(a);
            else s.packing = static_cast<unsigned>(*n);
        } else if (o == "WX") plan.warnings_are_errors = true;
        else if (o == "w") s.warning_level = 0;
        else if (o.size() == 2 && o[0] == 'W' && o[1] >= '0' && o[1] <= '3') s.warning_level = o[1] - '0';
        else if (o == "X") plan.ignores_include = true;
        else if (o.starts_with("Ta")) plan.sources.push_back(value(2));
        else if (o == "coff" || o == "omf") s.is_coff = o == "coff";
        else if (o == "Sa") s.listing.shows_all = true;
        else if (o == "Sg") s.listing.shows_written = true;
        else if (o == "Sx") s.listing.shows_skipped = true;
        else if (o == "Sn") s.listing.has_names = false;
        else if (o == "Sf") plan.lists_first_pass = true;
        else if (o == "Sc") plan.lists_times = true;
        else if (o.starts_with("St")) s.listing.title = value(2);
        else if (o.starts_with("Ss")) s.listing.subtitle = value(2);
        else if (o.starts_with("Sl") || o.starts_with("Sp")) {
            const std::int64_t n = number_of(value(2), 10).value_or(-1);
            const bool is_width = o[1] == 'l';
            if (n == 0 || (n >= (is_width ? 60 : 10) && n <= 255)) (is_width ? s.listing.width : s.listing.length) = static_cast<unsigned>(n);
            else plan.warnings += std::format("ASM : warning A4008: value not allowed, there is no limit : /{}\n", o.substr(0, 2));
        } else if (o.starts_with("H")) continue;    // (how long outside names may be: ours have no limit)
        else refuse(a);
    }
    if (s.is_510 && !s.are_letters_said) s.letters = Settings::Case::Capitals;
    if (s.listing.is_made && plan.lists_first_pass) refuse("/Sf");
    if (s.listing.is_made && plan.lists_times) refuse("/Sc");
    return plan;
}

}  // namespace

Result assemble(const std::vector<std::string>& arguments, const Environment& environment) {
    Result result;
    std::vector<std::string> all;
    Plan plan = plan_of(arguments);
    if (!plan.is_for_builds)
        if (const auto usual = environment("ML")) {
            all = split_at_blanks(*usual);
            all.insert(all.end(), arguments.begin(), arguments.end());
            plan = plan_of(std::move(all));
        }
    const auto fail = [&](const std::string& what) {
        result.out += "ASM : fatal error " + what + "\n";
        result.exit_code = 1;
        return result;
    };
    if (!plan.refusal.empty()) return fail("A1013: not supported : " + plan.refusal);
    if (plan.sources.empty()) return fail("A1017: missing source filename");
    if (!plan.is_compile_only && !plan.only_checks) return fail("A1013: not supported : linking (give /c, then use the linker)");
    result.out += plan.warnings;
    if (!plan.ignores_include)
        if (const auto folders = environment("INCLUDE"))
            for (std::string_view rest = *folders; !rest.empty();) {
                const std::size_t end = std::min(rest.find(';'), rest.size());
                if (end != 0) plan.settings.include_folders.emplace_back(rest.substr(0, end));
                rest.remove_prefix(std::min(end + 1, rest.size()));
            }

    for (const std::string& name : plan.sources) {
        const std::optional<std::string> text = read_file(name);
        if (!text) return fail("A1000: cannot open file : " + name);
        if (!plan.is_quiet && !plan.is_for_builds) result.out += " Assembling: " + name + "\n";
        Settings settings = plan.settings;
        settings.source_name = name;
        const int level = settings.warning_level;
        const bool is_coff = settings.is_coff;
        Assembler assembler(std::move(settings), read_file);
        bool is_right = assembler.assemble(*text);
        result.out += assembler.output();
        const auto as_line = [](const Message& m) {
            const std::string_view how = m.number < 2000 ? "fatal error" : m.is_error() ? "error" : "warning";
            const std::string where = m.line == 0 ? m.file : std::format("{}({})", m.file, m.line);
            return std::format("{} : {} A{}: {}", where, how, m.number, text_of(m));
        };
        for (const Message& m : assembler.messages()) {
            if (!m.is_error() && level == 0) continue;
            if (!m.is_error() && plan.warnings_are_errors) is_right = false;
            // (our builds look for the line and the word, and count the errors)
            if (plan.is_for_builds) result.err += std::format("{}({}): {}! {}{}: {}\n", m.file, m.line, m.is_error() ? "Error" : "Warning", m.is_error() ? 'E' : 'W', m.number, text_of(m));
            else result.out += as_line(m) + "\n";
        }
        // A file that is made has the source's name, unless it was given another.
        const auto made_name = [&](const std::string& given, const char* extension) {
            const bool is_folder = given.empty() || given.ends_with('\\') || given.ends_with('/');
            return is_folder ? given + std::filesystem::path(name).filename().replace_extension(extension).string() : given;
        };
        if (plan.settings.listing.is_made) {
            const sys::LocalTime now = sys::local_time();
            const Listing::Heading heading{.program = "CodeBreaker's assembler",
                                           .when = std::format("{:02}/{:02}/{:02} {:02}:{:02}:{:02}", now.month, now.day, now.year % 100, now.hour, now.minute, now.second),
                                           .source = name};
            const std::string listing = assembler.listing(heading, as_line);
            const std::string file = made_name(plan.listing, ".lst");
            if (!write_file(file, std::span(reinterpret_cast<const std::uint8_t*>(listing.data()), listing.size()))) return fail("A1000: cannot open file : " + file);
        }
        const std::string object = made_name(plan.object, ".obj");
        if (!is_right) {
            std::error_code ignored;            // (an object of an earlier run is not taken for this one's)
            if (!plan.only_checks) std::filesystem::remove(fs::from_text(tool_folder::resolve(object.c_str())), ignored);
            result.exit_code = plan.is_for_builds ? std::max(1, result.exit_code + static_cast<int>(std::ranges::count_if(assembler.messages(), &Message::is_error))) : 1;
            continue;
        }
        if (plan.only_checks) continue;
        std::vector<Assembler::SourceFile> sources;
        if (plan.is_for_builds) {
            sources.push_back({full_name(name), changed_at(name)});
            for (const std::string& one : assembler.included()) sources.push_back({full_name(one), changed_at(one)});
        }
        if (!is_coff) assembler.add_debug_segments(object);
        const std::vector<std::uint8_t> bytes = is_coff ? assembler.coff_file(name, object) : assembler.object_file(plan.is_for_builds ? full_name(name) : name, sources);
        if (!write_file(object, bytes)) return fail("A1000: cannot open file : " + object);
    }
    return result;
}

}  // namespace cb::build::own_masm
