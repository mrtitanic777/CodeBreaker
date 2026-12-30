#include "build/front/dll_definitions.hpp"

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <format>
#include <map>
#include <optional>
#include <set>
#include <system_error>
#include <utility>

#include "build/front/command_line.hpp"
#include "build/front/link_command.hpp"

namespace cb::build::front {
namespace {

using Words = std::vector<std::string>;

// 1000, 0x1000
std::optional<std::uint32_t> number_in(std::string_view s) {
    const bool is_hex = s.starts_with("0x") || s.starts_with("0X");
    if (is_hex) s.remove_prefix(2);
    std::uint32_t v = 0;
    const auto [end, fault] = std::from_chars(s.data(), s.data() + s.size(), v, is_hex ? 16 : 10);
    if (s.empty() || fault != std::errc() || end != s.data() + s.size()) return std::nullopt;
    return v;
}
// ... as the options for the linker have it.
std::string hex(std::string_view s) { return std::format("0x{:x}", number_in(s).value_or(0)); }

class Reading {
public:
    Reading(DllDefinitions& out, const std::string& file) : out_(out), file_(file) {}

    void read(std::string_view text) {
        std::string part;
        for (Words& words : lines_of_definitions(text)) {
            if (out_.is_wrong) return;
            if (words.empty()) continue;
            if (is_statement(words[0])) {
                part = words[0];
                words.erase(words.begin());
                if (words.empty()) continue;
            } else if (part != "EXPORTS" && part != "SECTIONS" && part != "SEGMENTS" && part != "IMPORTS") {
                say("warning LNK4017: " + words[0] + " statement not supported; ignored");
                continue;
            }
            if (part == "EXPORTS") put_export(words);
            else if (part == "STUB") say("warning LNK4017: STUB statement not supported; ignored");
            else option(part, words);
        }
        out_.dll.description = description_of(text);
    }

    // NAME or NAME=SYMBOL, then what is said of it: the number, NONAME, and one of DATA, CONSTANT and PRIVATE.
    void put_export(const Words& words) {
        Export e;
        const std::size_t equals = std::min(words[0].find('='), words[0].size());
        e.name = words[0].substr(0, equals);
        if (equals < words[0].size()) e.inside = words[0].substr(equals + 1);
        e.is_passed_on = e.inside.find('.') != std::string::npos;
        std::size_t next = 1;
        const auto takes = [&](std::string_view word) {
            const bool is_there = next < words.size() && lower_case(words[next]) == word;
            next += is_there ? 1 : 0;
            return is_there;
        };
        if (next < words.size() && words[next].starts_with('@')) {
            const std::string number = words[next++].substr(1);
            const auto n = number_in(number);
            constexpr std::uint32_t kMost = 0xFFFF;
            if (!n || *n == 0 || *n > kMost) return fail("error LNK1119: invalid ordinal number \"" + number + "\"");
            e.number = *n;
            e.is_by_number = true;
            e.has_name = !takes("noname");
        }
        if (takes("data")) e.is_data = true;
        else if (takes("constant")) e.is_constant = true;
        else if (takes("private")) e.is_private = true;
        if (next < words.size()) return fail("error LNK1122: invalid keyword \"" + words[next] + "\"");
        std::vector<Export>& all = out_.dll.all;
        if (std::ranges::any_of(all, [&](const Export& o) { return o.name == e.name; })) return;       // (the first one counts)
        if (e.number != 0 && std::ranges::any_of(all, [&](const Export& o) { return o.number == e.number; })) return fail(std::format("error LNK1121: duplicate ordinal number \"{}\"", e.number));
        all.push_back(std::move(e));
    }

private:
    // (in capitals only, as LIB 2.50 knows them; EXETYPE, CODE and DATA are of 16 bits and say nothing here)
    static bool is_statement(const std::string& word) {
        static const std::set<std::string, std::less<>> kStatements = {"NAME", "LIBRARY", "DESCRIPTION", "STACKSIZE", "HEAPSIZE", "EXPORTS", "SECTIONS", "SEGMENTS", "IMPORTS", "VERSION", "EXETYPE", "CODE", "DATA", "STUB"};
        return kStatements.contains(word);
    }
    void say(const std::string& what) { out_.said.push_back(file_ + " : " + what); }
    void fail(const std::string& what) {
        say(what);
        out_.is_wrong = true;
    }
    void add(const std::string& for_linker) { out_.dll.for_linker += " " + for_linker; }

    // What the definition file says to the linker goes on to it in the .exp file.
    void option(const std::string& part, const Words& words) {
        if (part == "NAME" || part == "LIBRARY") {
            const bool is_library = part == "LIBRARY";
            for (const std::string& w : words) {
                if (lower_case(w).starts_with("base=")) {
                    add("-BASE:" + hex(std::string_view(w).substr(5)));
                } else if (out_.dll.dll.empty()) {
                    out_.dll.dll = extension(w).empty() ? w + (is_library ? ".dll" : ".EXE") : w;
                    if (is_library) add("-DLL");
                    add("-OUT:" + out_.dll.dll);
                }
            }
        } else if (part == "STACKSIZE" || part == "HEAPSIZE") {
            const std::string sizes = hex(words[0]) + (words.size() > 1 ? "," + hex(words[1]) : "");
            if (part == "HEAPSIZE") return add("-HEAP:" + sizes);
            add("-STACK:" + sizes);
            add("-STACK:" + sizes);     // (LIB writes it twice)
        } else if (part == "VERSION") {
            const std::string_view version = words[0];
            const std::size_t dot = std::min(version.find('.'), version.size());
            add("-VERSION:" + hex(version.substr(0, dot)) + (dot < version.size() ? "." + hex(version.substr(dot + 1)) : ""));
        } else if (part == "SECTIONS") {
            static const std::map<std::string, std::string, std::less<>> kLetters = {{"read", "R"}, {"write", "W"}, {"execute", "E"}, {"shared", "S"}, {"discardable", "D"}, {"readwrite", "RW"}, {"executeread", "ER"}};
            std::set<char> letters;
            for (std::size_t i = 1; i < words.size(); ++i)
                if (const auto known = kLetters.find(lower_case(words[i])); known != kLetters.end()) letters.insert(known->second.begin(), known->second.end());
            if (!letters.empty()) add("-SECTION:" + words[0] + "," + std::string(letters.begin(), letters.end()));
        }
    }

    DllDefinitions& out_;
    const std::string& file_;
};

}  // namespace

DllDefinitions read_dll_definitions(std::string_view text, const std::string& file) {
    DllDefinitions out;
    Reading(out, file).read(text);
    return out;
}

void add_export(DllDefinitions& to, const std::string& option, const std::string& file) {
    Words words(1);
    for (const char c : option) {
        if (c == ',') words.emplace_back();
        else words.back() += c;
    }
    std::erase_if(words, [](const std::string& w) { return w.empty(); });
    if (!words.empty()) Reading(to, file).put_export(words);
}

}  // namespace cb::build::front
