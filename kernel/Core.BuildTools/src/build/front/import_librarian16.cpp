// IMPLIB: the import library of 16-bit DLLs, made from the DLLs themselves or from their definition files. Each export is a module of its own, which has
// nothing but a comment that says where the function is.
#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>
#include <string_view>
#include <system_error>
#include <utility>

#include "build/front/librarian.hpp"
#include "build/front/library_dictionary.hpp"
#include "build/switch_word.hpp"

namespace cb::build::front {
namespace {

using Bytes = std::vector<std::uint8_t>;

struct Import {
    std::string name, dll;
    std::uint32_t number = 0;       // 0: Windows is to look for the name
    bool says_name = false;         // the name in the DLL is said once more (of one read from the DLL)
};

void put(Bytes& to, std::uint32_t v, int size) {
    for (int i = 0; i < size; ++i) to.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
}
void put_name(Bytes& to, std::string_view name) {
    to.push_back(static_cast<std::uint8_t>(name.size()));
    to.insert(to.end(), name.begin(), name.end());
}

// ---- a definition file

struct Word {
    std::string text;
    int line = 1;
    bool is_first = false, is_quoted = false;       // (first: of its line)
};

std::vector<Word> words_of_definitions(std::string_view text) {
    std::vector<Word> out;
    int line = 1;
    bool is_first = true;
    for (std::size_t i = 0; i < text.size() && text[i] != '\x1A';) {
        const char c = text[i];
        if (c == '\n') {
            ++line;
            is_first = true;
            ++i;
        } else if (std::isspace(static_cast<unsigned char>(c)) != 0) {
            ++i;
        } else if (c == ';') {
            i = std::min(text.find('\n', i), text.size());
        } else {
            Word w{{}, line, std::exchange(is_first, false), c == '"' || c == '\''};
            std::size_t end = i + 1;
            if (w.is_quoted) {
                end = std::min(text.find_first_of(std::string{c, '\n'}, end), text.size());
                w.text = text.substr(i + 1, end - i - 1);
                i = end < text.size() && text[end] == c ? end + 1 : end;
            } else {
                constexpr std::string_view kAlone = "=@";
                if (kAlone.find(c) == std::string_view::npos) end = std::min(text.find_first_of(" \t\r\n;=@\x1A", end), text.size());
                // (an @ or a = belongs to a name of C++ that begins with ?)
                if (c == '?') end = std::min(text.find_first_of(" \t\r\n;", i), text.size());
                w.text = text.substr(i, end - i);
                i = end;
            }
            out.push_back(std::move(w));
        }
    }
    return out;
}

// 16, 0x10, 020
std::optional<std::uint32_t> number_in(std::string_view s) {
    int base = 10;
    if (s.starts_with("0x") || s.starts_with("0X")) {
        base = 16;
        s.remove_prefix(2);
    } else if (s.size() > 1 && s[0] == '0') {
        base = 8;
    }
    std::uint32_t v = 0;
    const auto [end, fault] = std::from_chars(s.data(), s.data() + s.size(), v, base);
    if (s.empty() || fault != std::errc() || end != s.data() + s.size()) return std::nullopt;
    return v;
}

class Definitions {
public:
    Definitions(const Host& host, std::vector<Import>& out) : host_(host), out_(out) {}

    // Nothing, or what is wrong.
    std::optional<std::string> read(const std::string& file, std::string_view text) {
        dll_ = base_name(file);
        if (!statements(text, 0)) return file + "(" + std::to_string(line_) + ") : fatal error IM1602: syntax error in module-definition file";
        return std::nullopt;
    }

private:
    static bool is_one_of(const Word& w, const std::set<std::string, std::less<>>& all) { return !w.is_quoted && all.contains(lower_case(w.text)); }

    bool statements(std::string_view text, int depth) {
        static const std::set<std::string, std::less<>> kStatements = {"library", "name", "exports", "include", "description", "exetype", "stub", "code", "data", "segments", "sections", "heapsize", "stacksize", "imports", "protmode", "realmode", "old", "apploader"};
        static const std::set<std::string, std::less<>> kOfLibrary = {"initglobal", "initinstance"}, kOfExport = {"residentname", "nodata", "noname", "private"};
        const std::vector<Word> words = words_of_definitions(text);
        const auto fail = [&](std::size_t i) {
            line_ = words.empty() ? 1 : words[std::min(i, words.size() - 1)].line;
            return false;
        };
        if (words.empty() && depth == 0) return fail(0);
        // (an INCLUDE among the exports goes on with them)
        for (std::size_t i = 0; i < words.size();) {
            const bool is_statement = is_one_of(words[i], kStatements);
            if (!is_statement && !in_exports_) return fail(i);
            const std::string statement = is_statement ? lower_case(words[i].text) : "";
            if (is_statement) ++i;
            if (statement == "include") {
                if (i == words.size()) return fail(i);
                const auto more = host_.read(words[i].text);
                constexpr int kDeepest = 10;
                if (!more || depth == kDeepest) return fail(i);
                if (!statements(*more, depth + 1)) return false;
                ++i;
            } else if (statement == "library" || statement == "name") {
                in_exports_ = false;
                if (i < words.size() && !is_one_of(words[i], kStatements)) dll_ = base_name(words[i++].text);
                if (statement == "library") {
                    if (i < words.size() && is_one_of(words[i], kOfLibrary)) ++i;
                } else {
                    while (i < words.size() && !is_one_of(words[i], kStatements)) ++i;
                }
            } else if (statement == "exports") {
                in_exports_ = true;
            } else if (is_statement) {
                in_exports_ = false;
                while (i < words.size() && !(words[i].is_first && is_one_of(words[i], kStatements))) ++i;
            } else {
                Import one{words[i++].text, dll_};
                const auto is = [&](std::string_view what) { return i < words.size() && !words[i].is_quoted && words[i].text == what; };
                if (is("=")) {
                    if (++i == words.size() || words[i].text.find('.') != std::string::npos) return fail(i);
                    ++i;
                }
                if (is("@")) {
                    const auto number = ++i < words.size() ? number_in(words[i].text) : std::nullopt;
                    if (!number) return fail(i);
                    one.number = *number & 0xFFFF;
                    ++i;
                }
                bool is_private = false;
                for (; i < words.size() && is_one_of(words[i], kOfExport); ++i) is_private |= lower_case(words[i].text) == "private";
                if (i < words.size() && !words[i].is_quoted && number_in(words[i].text)) ++i;       // (words of stack, of old)
                if (!is_private) out_.push_back(std::move(one));
            }
        }
        return true;
    }

    const Host& host_;
    std::vector<Import>& out_;
    std::string dll_;
    bool in_exports_ = false;
    int line_ = 1;
};

// ---- a DLL

// The names that stay in memory are imported by name, the others by number. The first of each table is no export: the DLL's name and its description.
bool read_dll(std::string_view file, std::vector<Import>& out) {
    const auto number = [&](std::size_t at, int size) {
        std::size_t v = 0;
        for (int i = 0; i < size && at + static_cast<std::size_t>(i) < file.size(); ++i) v |= static_cast<std::size_t>(static_cast<unsigned char>(file[at + static_cast<std::size_t>(i)])) << (8 * i);
        return v;
    };
    constexpr std::size_t kNewHeader = 0x3C, kSizeOfHeader = 0x40, kSizeOfOthers = 0x20, kResident = 0x26, kOthers = 0x2C;
    const std::size_t header = number(kNewHeader, 4);
    if (header >= file.size() || file.size() - header < kSizeOfHeader || file.substr(header, 2) != "NE") return false;
    std::string dll;
    const auto table = [&](std::size_t at, std::size_t end, bool is_resident) {
        for (bool is_first = true; at < end && file[at] != 0; is_first = false) {
            const std::size_t size = number(at, 1);
            if (size + 3 > end - at) return;
            const std::string name(file.substr(at + 1, size));
            if (!is_first) out.push_back({name, dll, is_resident ? 0 : static_cast<std::uint32_t>(number(at + 1 + size, 2)), is_resident});
            else if (is_resident) dll = name;
            at += size + 3;
        }
    };
    table(header + number(header + kResident, 2), file.size(), true);
    const std::size_t others = number(header + kOthers, 4), size = number(header + kSizeOfOthers, 2);
    if (others < file.size()) table(others, others + std::min(size, file.size() - others), false);
    return true;
}

// ---- the library

Bytes module_of(const Import& one) {
    constexpr std::uint8_t kModuleBegin = 0x80, kComment = 0x88, kModuleEnd = 0x8A, kForLinker = 0xA0, kIsImport = 1;
    Bytes out;
    const auto record = [&](std::uint8_t kind, const Bytes& what) {
        out.push_back(kind);
        put(out, static_cast<std::uint32_t>(what.size() + 1), 2);
        out.insert(out.end(), what.begin(), what.end());
        out.push_back(0);       // (no check sum)
    };
    Bytes name, comment = {0, kForLinker, kIsImport, static_cast<std::uint8_t>(one.number != 0 ? 1 : 0)};
    put_name(name, one.name);
    put_name(comment, one.name);
    put_name(comment, one.dll);
    if (one.number != 0) put(comment, one.number, 2);
    else put_name(comment, one.says_name ? one.name : "");
    record(kModuleBegin, name);
    record(kComment, comment);
    record(kModuleEnd, {0});
    return out;
}

Bytes library_of(const std::vector<Import>& imports, const std::vector<bool>& is_found, bool tells_case) {
    constexpr std::size_t kPage = 16;
    constexpr std::uint8_t kLibraryBegin = 0xF0, kLibraryEnd = 0xF1;
    Bytes out(kPage);
    std::vector<std::pair<std::string, std::uint32_t>> names;
    for (std::size_t i = 0; i < imports.size(); ++i) {
        if (is_found[i]) names.emplace_back(imports[i].name, static_cast<std::uint32_t>(out.size() / kPage));
        const Bytes module = module_of(imports[i]);
        out.insert(out.end(), module.begin(), module.end());
        out.resize((out.size() + kPage - 1) / kPage * kPage);
    }
    const std::size_t end = out.size(), dictionary = (end + 4 + kDictionaryBlock - 1) / kDictionaryBlock * kDictionaryBlock;
    Bytes last = {kLibraryEnd};
    put(last, static_cast<std::uint32_t>(dictionary - end - 3), 2);
    out.insert(out.end(), last.begin(), last.end());
    out.resize(dictionary);
    const Bytes table = library_dictionary(names, names.empty() ? 1 : 2);
    Bytes head = {kLibraryBegin};
    put(head, kPage - 3, 2);
    put(head, static_cast<std::uint32_t>(dictionary), 4);
    put(head, static_cast<std::uint32_t>(table.size() / kDictionaryBlock), 2);
    put(head, tells_case ? 1 : 0, 1);
    std::ranges::copy(head, out.begin());
    out.insert(out.end(), table.begin(), table.end());
    return out;
}

constexpr std::string_view kUsage =
    "Usage: IMPLIB [options] <output library> <.DEF/.DLL file list>\n"
    "Options: /?\n"
    "\t\t /help\n"
    "\t\t /nowep\n"
    "\t\t /noignorecase\n"
    "\t\t /nologo\n"
    "\t\t /ntdll\n";

}  // namespace

Compiled run_import_librarian16(const std::vector<std::string>& arguments, const Host& host) {
    Compiled out;
    const auto fail = [&](const std::string& line) {
        out.out += line + "\n";
        out.exit_code = 1;
    };
    bool tells_case = false, leaves_out_wep = false, is_nt = false;
    std::size_t next = 0;
    for (; next < arguments.size() && is_switch_word(arguments[next]); ++next) {
        const std::string name = lower_case(std::string_view(arguments[next]).substr(1));
        const auto is = [&](std::string_view full, std::size_t least) { return name.size() >= least && full.starts_with(name); };
        if (name == "?" || is("help", 1)) return {0, std::string(kUsage)};
        if (is("noignorecase", 2)) tells_case = true;
        else if (is("nowep", 3)) leaves_out_wep = true;
        else if (is("ntdll", 2)) is_nt = true;
        else if (!is("nologo", 3)) out.out += "IMPLIB : error IM4601: unrecognized option '" + arguments[next] + "'; option ignored\n";
    }
    if (next == arguments.size()) return {0, out.out + std::string(kUsage)};
    const std::string& made = arguments[next++];
    if (next == arguments.size() || (arguments[next].starts_with('/') && is_switch_word(arguments[next]))) {
        fail("IMPLIB : fatal error IM1608: no .DLL or .DEF file specified");
        return out;
    }
    std::vector<Import> imports;
    for (; next < arguments.size(); ++next) {
        const std::string& file = arguments[next];
        const auto text = host.read(file);
        if (!text) {
            fail("IMPLIB : fatal error IM1604: " + file + " : cannot open file - No such file or directory");
            return out;
        }
        if (text->starts_with("MZ")) {
            if (!read_dll(*text, imports)) fail("IMPLIB : error IM2603: " + file + " : invalid .DLL file");
        } else if (const auto wrong = Definitions(host, imports).read(file, *text)) {
            fail(*wrong);
            return out;
        }
    }
    if (leaves_out_wep) std::erase_if(imports, [](const Import& i) { return i.name == "WEP"; });
    std::set<std::string> known;
    std::vector<bool> is_found;
    for (Import& i : imports) {
        constexpr std::size_t kLongest = 127;
        if (i.name.size() > kLongest) {
            fail("IMPLIB : fatal error IM1600: name too long: " + i.name);
            return out;
        }
        if (is_nt) i.dll += ".dll";
        is_found.push_back(known.insert(tells_case ? i.name : lower_case(i.name)).second);
        if (!is_found.back()) fail("IMPLIB : error IM2601: " + i.name + " multiply defined");
    }
    if (!host.write(made, library_of(imports, is_found, tells_case))) fail("IMPLIB : fatal error IM1603: " + made + " : cannot create file - No such file or directory");
    return out;
}

}  // namespace cb::build::front
