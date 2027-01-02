#include "build/rc/command_line.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string_view>
#include <utility>

#include "build/switch_word.hpp"
#include "core/text.hpp"

namespace cb::build::rc {
namespace {

constexpr std::string_view kHelp16 =
    "Usage:\trc [switches] .RC input file [.EXE output file]\n"
    "Switches:\n"
    "   -r   Make a .RES file only\n"
    "   -l  *The program uses expanded memory (LIM 3.2)\n"
    "   -e  *It is a driver that uses expanded memory\n"
    "   -m  *Each instance has expanded memory of its own\n"
    "   -p  *It is a library of one program\n"
    "   -t  *It runs in protected mode only\n"
    "   -k  *The segments keep their order (they are not sorted for fast loading)\n"
    "   -31 *It is for Windows 3.1 (the usual)\n"
    "   -30 *It is for Windows 3.0\n"
    "   -v   Say what is done\n"
    "   -d   Define a name\n"
    "   -fo  The name of the .RES file\n"
    "   -fe  The name of the .EXE file\n"
    "   -i   A folder more for #include\n"
    "   -x   The variable INCLUDE does not count\n"
    "   -z   No check for RCINCLUDE (nothing to do here)\n"
    "\n"
    "   * == not with -r\n";
constexpr std::string_view kHelp32 =
    "Usage:  rc [options] .RC input file\n"
    "Switches:\n"
    "   /r    Make a .RES file (the usual)\n"
    "   /v    Say what is done\n"
    "   /d    Define a name\n"
    "   /fo   The name of the .RES file\n"
    "   /l    The language of the resources, a hexadecimal number\n"
    "   /i    A folder more for #include\n"
    "   /x    The variable INCLUDE does not count\n"
    "   /c    The code page of the texts\n";

bool is_switch(std::string_view word) { return word.size() > 1 && is_switch_word(word); }

// The name without its ending, and the ending with its dot.
std::pair<std::string_view, std::string_view> parts_of(std::string_view name) {
    const std::size_t dot = name.find_last_of("./\\:");
    if (dot == std::string_view::npos || name[dot] != '.') return {name, {}};
    return {name.substr(0, dot), name.substr(dot)};
}

struct Stop {
    std::string said;
    int exit_code = 1;
};

class Parser {
public:
    Parser(const std::vector<std::string>& arguments, bool is_32) : arguments_(arguments) { out_.options.is_32 = is_32; }

    CommandLine run() {
        try {
            if (arguments_.empty() && !is_32()) stop(1007, "Invalid usage.  Use RC -? for Help");
            if (!arguments_.empty() && arguments_[0] == "--module") {         // (ours alone, for the module builds)
                out_.options.is_of_module = true;
                ++at_;
            }
            while (at_ < arguments_.size() && is_switch(arguments_[at_])) switches(arguments_[at_++]);
            files();
        } catch (Stop& s) {
            out_.said = std::move(s.said);
            out_.exit_code = s.exit_code;
        }
        return std::move(out_);
    }

private:
    bool is_32() const { return out_.options.is_32; }
    [[noreturn]] void stop(int number, std::string_view text) const { throw Stop{std::format("RC : fatal error {}{}: {}", is_32() ? "RC" : "RW", number, text)}; }

    void switches(std::string_view word);
    // Whether the letter at the start of `rest` is a switch of the 16-bit RC's; `rest` goes on behind it.
    bool switch_16(std::string_view& rest);
    bool switch_32(std::string_view& rest);
    // What belongs to a switch: the rest of its word, or the next one.
    std::optional<std::string> value(std::string_view& rest) {
        std::optional<std::string> out;
        if (!rest.empty()) out = std::string(rest);
        else if (at_ < arguments_.size()) out = arguments_[at_++];
        rest = {};
        return out;
    }
    void add_folders(std::string_view all) {
        for (const std::string_view f : text::split(all, ';'))
            if (!f.empty()) out_.folders.emplace_back(f);
    }
    void language(const std::optional<std::string>& given);
    void code_page(const std::optional<std::string>& given);
    void files();

    const std::vector<std::string>& arguments_;
    std::size_t at_ = 0;
    CommandLine out_;
    std::string res_, program_;     // of -fo and -fe
    bool is_res_only_ = false, is_for_program_ = false;
};

char lower(char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); }

void Parser::switches(std::string_view word) {
    std::string_view rest = word.substr(1);
    while (!rest.empty()) {
        const std::string_view here = rest;
        if (is_32() ? switch_32(rest) : switch_16(rest)) continue;
        const std::string shown = (here.size() + 1 == word.size() ? word[0] : '-') + std::string(here);
        if (!is_32() && lower(here[0]) == 'f') stop(1003, "Invalid switch, " + shown);
        if (!is_32()) stop(1006, "Invalid switch: " + shown + ".");
        if (lower(here[0]) == 'f') stop(1103, "invalid option, " + shown);
        stop(1106, "invalid option: " + shown);
    }
}

bool Parser::switch_16(std::string_view& rest) {
    const auto mark = [&](std::uint16_t bits) {
        out_.binding.marks |= bits;
        is_for_program_ = true;
    };
    if (text::lower(rest) == "nologo") {        // (as every makefile of Visual C++ 1.5 gives it; no version is shown anyway)
        rest = {};
        return true;
    }
    const char c = lower(rest[0]);
    const char next = rest.size() > 1 ? lower(rest[1]) : '\0';
    std::size_t count = 1;
    switch (c) {
    case '?':
    case 'h': throw Stop{std::string(kHelp16), 1};
    case 'r': is_res_only_ = true; break;
    case 'v': out_.is_verbose = true; break;
    case 'x': out_.ignores_include = true; break;
    case 'z': break;
    case 'l': mark(mark::kUsesEms); break;
    case 'm': mark(mark::kMultipleInstance); break;
    case 'e': mark(mark::kEmsDriver); break;
    case 'p': mark(mark::kPrivateLibrary); break;
    case 't': mark(mark::kProtectedOnly); break;
    case 'k': is_for_program_ = out_.binding.keeps_order = true; break;
    case '3':
        if (next != '0' && next != '1') return false;
        out_.binding.version = next == '0' ? 0x300 : 0x30A;
        is_for_program_ = true;
        count = 2;
        break;
    case 'd':
    case 'i':
        rest.remove_prefix(1);
        if (const auto v = value(rest); v && c == 'd') out_.definitions.push_back(*v);
        else if (v) add_folders(*v);
        return true;
    case 'f':
        if (next != 'o' && next != 'e') return false;
        rest.remove_prefix(2);
        (next == 'o' ? res_ : program_) = value(rest).value_or("");
        return true;
    default: return false;
    }
    rest.remove_prefix(count);
    return true;
}

bool Parser::switch_32(std::string_view& rest) {
    const char c = lower(rest[0]);
    const char next = rest.size() > 1 ? lower(rest[1]) : '\0';
    if (std::string_view("?hrvxdilcs").find(c) == std::string_view::npos && !(c == 'f' && next == 'o')) return false;
    if (c == 's') throw Stop{"RC : fatal error : /s, which Microsoft's RC takes without a word about it, is not done by this one"};
    rest.remove_prefix(c == 'f' ? 2 : 1);
    switch (c) {
    case '?':
    case 'h': throw Stop{std::string(kHelp32), 0};
    case 'v': out_.is_verbose = true; break;
    case 'x': out_.ignores_include = true; break;
    case 'd':
        if (const auto v = value(rest)) out_.definitions.push_back(*v);
        break;
    case 'i': {
        const auto v = value(rest);
        if (!v) stop(1201, "invalid option; missing include path after /i");
        add_folders(*v);
        break;
    }
    case 'f': {
        const auto v = value(rest);
        if (!v) stop(1101, "no resource binary filename specified.");
        res_ = *v;
        break;
    }
    case 'l': language(value(rest)); break;
    case 'c': code_page(value(rest)); break;
    default: break;                 // (/r)
    }
    return true;
}

void Parser::language(const std::optional<std::string>& given) {
    if (!given) stop(1202, "invalid option - missing default language ID after /l");
    std::string_view digits = *given;
    if (digits.starts_with("0x") || digits.starts_with("0X")) digits.remove_prefix(2);
    std::uint32_t number = 0;
    constexpr int kHexadecimal = 16;
    if (std::from_chars(digits.data(), digits.data() + digits.size(), number, kHexadecimal).ptr == digits.data()) stop(1203, "invalid hexadecimal default language ID specified");
    out_.options.language = static_cast<std::uint16_t>(number);
}

void Parser::code_page(const std::optional<std::string>& given) {
    if (!given) stop(1204, "invalid switch; missing code page after /c");
    int number = 0;
    if (std::from_chars(given->data(), given->data() + given->size(), number).ptr == given->data() || number == 0) stop(1205, "invalid code page");
    constexpr int kWestern = 1252, kUtf8 = 65001, kLatin1 = 28591;
    if (number != kWestern && number != kUtf8 && number != kLatin1) throw Stop{std::format("RC : fatal error : code page {} is not done by this resource compiler, only {}, {} and {}", number, kWestern, kUtf8, kLatin1)};
    out_.options.code_page = number;
}

void Parser::files() {
    const std::vector<std::string> names(arguments_.begin() + static_cast<std::ptrdiff_t>(std::min(at_, arguments_.size())), arguments_.end());
    if (is_32()) {
        if (names.size() != 1) stop(1107, "invalid usage; use RC /? for Help");
        const auto [stem, ending] = parts_of(names[0]);
        if (text::iequals(ending, ".res")) stop(1208, "input file has .RES extension");
        out_.script = ending.empty() ? names[0] + ".rc" : names[0];
        out_.res = res_.empty() ? std::string(stem) + ".res" : res_;
        return;
    }
    if (names.empty()) stop(1010, "Could not open .RC");
    if (is_res_only_ && is_for_program_)
        out_.warning = "RC : warning RW4001: .EXE processing options(-L -M -P -T -E -K -31 or -30)\n\t  specified when no executable file will be processed.";
    const auto [stem, ending] = parts_of(names[0]);
    if (!is_res_only_) out_.program = names.size() > 1 ? names[1] : !program_.empty() ? program_ : std::string(stem) + ".exe";
    if (text::iequals(ending, ".exe") || text::iequals(ending, ".dll") || text::iequals(ending, ".drv")) {      // (a program alone: only its header and its segments)
        out_.program = names[0];
        out_.is_bound_only = true;
        return;
    }
    out_.script = ending.empty() ? names[0] + ".rc" : names[0];
    out_.is_bound_only = text::iequals(ending, ".res");
    if (out_.is_bound_only && is_res_only_) throw Stop{"RC : fatal error : -r and a .RES file: there is nothing to make"};     // (Microsoft's empties the file)
    out_.res = out_.is_bound_only ? names[0] : res_.empty() ? std::string(stem) + ".res" : res_;
}

}  // namespace

CommandLine parse_command_line(const std::vector<std::string>& arguments, bool is_32) { return Parser(arguments, is_32).run(); }

}  // namespace cb::build::rc
