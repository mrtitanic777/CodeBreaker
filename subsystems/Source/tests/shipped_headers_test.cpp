// Tests of config/knowledge/windows/openwatcom: what CodeBreaker carries of Open Watcom's headers, for a computer without Open Watcom.
//
// Each file there is the header of the same name with only what CodeBreaker's readers take from it (symbols/prototypes,
// symbols/sdk_structs and the constants of source/readable): the functions of Windows, the constants and the structures. On a machine
// with Open Watcom the first test reads both and compares everything read. With CB_REGOLD set it writes the files again first (after a
// change of Open Watcom's headers or of what a reader takes).
#include <algorithm>
#include <iostream>
#include <map>
#include <set>

#include "base/config.hpp"
#include "core/fs.hpp"
#include "core/regex.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"
#include "source/readable.hpp"
#include "symbols/prototypes.hpp"
#include "toolchain/watcom.hpp"

namespace stdfs = std::filesystem;
using namespace cb;

namespace {

namespace proto = symbols::prototypes;

// The header without comments; a line continued by a backslash is one line.
std::string plain(std::string s) {
    s = text::replace_all(s, "\r\n", "\n");
    std::string out;
    for (std::size_t i = 0; i < s.size();) {
        if (s.compare(i, 2, "//") == 0) {
            i = std::min(s.find('\n', i), s.size());
        } else if (s.compare(i, 2, "/*") == 0) {
            const std::size_t start = i;
            const std::size_t end = s.find("*/", i + 2);
            i = end == std::string::npos ? s.size() : end + 2;
            // rtutils.h leaves one open, up to the end of the next: the reader of the constants, which takes whole lines, finds those in it
            const std::string inside = s.substr(start, i - start);
            for (const std::string_view line : text::split(inside, '\n'))
                if (line.starts_with("#define")) out += "\n" + std::string(line) + "\n";
            out.push_back(' ');
        } else if (s.compare(i, 2, "\\\n") == 0) {
            i += 2;
            out.push_back(' ');
        } else {
            out.push_back(s[i++]);
        }
    }
    return out;
}

// Spaces and line ends as one space, the ends trimmed.
std::string one_line(std::string_view s) {
    std::string out;
    for (const char c : s) {
        if (!text::is_space(c)) out.push_back(c);
        else if (!out.empty() && out.back() != ' ') out.push_back(' ');
    }
    return std::string(text::trim(out));
}

bool kept_directive(const std::string& line) {
    static const Regex number(R"(^#define [A-Z][A-Z0-9_]+ \(? ?(\( ?\w+ ?\) ?)?-? ?(0x[0-9A-Fa-f]+|\d+)[uUlL]* ?\)?$)");
    static const Regex either(R"(^#define [A-Z][A-Z0-9_]+ \( ?[A-Z][A-Z0-9_]*( ?\| ?[A-Z][A-Z0-9_]*)+ ?\)$)");
    static const Regex pack(R"(^# ?(include <(pshpack\d+|poppack)\.h>|pragma pack.*)$)");
    return number.search(line).has_value() || either.search(line).has_value() || pack.search(line).has_value();
}

// A declaration that ends at depth 0: a structure's or a pointer's typedef, or a function (a list in parentheses and no body).
bool kept_declaration(const std::string& d) {
    const std::size_t brace = d.find('{');
    if (brace != std::string::npos) return d.starts_with("typedef") && std::string_view(d).substr(0, brace).find("struct") != std::string_view::npos;
    if (d.starts_with("typedef")) return d.find('*') != std::string::npos && d.find('(') == std::string::npos;   // (a pointer to a structure)
    return d.find('(') != std::string::npos && !d.starts_with("DEFINE_") && !d.starts_with("STDMETHOD");
}

// What the readers take of one header, a declaration a line.
std::string condensed(const std::string& header, const std::string& name) {
    std::string out, statement;
    int depth = 0;
    const auto finish = [&] {
        std::string d = one_line(statement);
        statement.clear();
        depth = 0;
        if (kept_declaration(d)) out += d + "\n";
    };
    const std::string whole = plain(header);
    for (const std::string_view raw : text::split(whole, '\n')) {
        const std::string line = one_line(raw);
        if (line.empty()) continue;
        if (line[0] == '#') {
            if (depth > 0) statement += "\n" + line + "\n";   // (a structure with a condition in it is one the reader leaves alone)
            else if (kept_directive(line) && (raw.starts_with("#define") || !line.starts_with("#define"))) out += line + "\n";   // (the reader takes no indented one)
            continue;
        }
        if (depth == 0 && (line.starts_with("extern \"C\"") || line == "}" || line == "};")) {
            statement.clear();
            continue;
        }
        if (depth > 0 && line.starts_with("typedef")) {   // (the heads of one structure in the two branches of a condition)
            statement.clear();
            depth = 0;
        }
        for (const char c : line) {
            statement.push_back(c);
            if (c == '{') ++depth;
            if (c == '}' && depth > 0) --depth;
            if (c == ';' && depth == 0) finish();
        }
        statement.push_back(' ');
    }
    if (out.empty()) return {};
    return "/* " + name + ": declarations of Open Watcom's header (../LICENSE.txt; made by subsystems/Source/tests/shipped_headers_test.cpp) */\n" + out;
}

struct FolderRead {
    proto::PrototypeMap functions;
    std::vector<source::readable::Define> constants;
    symbols::sdk_structs::HeaderStructs structures;
};

FolderRead read_folder(const stdfs::path& folder) {
    proto::HeaderFolders folders;
    folders.w32 = {folder};
    proto::Headers headers = proto::read_headers(folders);
    const proto::PrototypeTable table(headers);
    const source::readable::Sdk sdk = source::readable::Sdk::read(folders, table);
    return {std::move(headers.w32), sdk.defines(), sdk.structures().data()};
}

template <class Map>
void compare(const std::string& what, const Map& original, const Map& carried) {
    std::size_t different = 0, told = 0;
    for (const auto& [name, value] : original) {
        const auto* other = carried.find(name);
        if (other != nullptr && *other == value) continue;
        ++different;
        if (told++ < 12) std::cerr << what << ": " << name << (other == nullptr ? " is missing\n" : " differs\n");
    }
    CB_CHECK_EQ(different, std::size_t{0});
    CB_CHECK_EQ(original.size(), carried.size());
}

}  // namespace

CB_TEST("source.shipped_headers.say_what_open_watcoms_do", [] {
    const config::Config config = config::Config::load(cb::testing::data_path(".."));
    const stdfs::path root = toolchain::watcom::OpenWatcom::from_settings(config.text("openwatcom")).root();
    if (root.empty()) throw testing::Skipped("needs OpenWatcom's headers");
    const stdfs::path carried = proto::HeaderFolders::shipped(config.checkout_root());
    for (const std::string folder : {"nt", "win"}) {
        const stdfs::path from = testing::require(root / "h" / folder, "OpenWatcom's headers");
        if (testing::regold_requested()) {
            stdfs::remove_all(carried / folder);
            fs::make_dirs(carried / folder);
            for (const auto& entry : stdfs::directory_iterator(from)) {
                const std::string name = fs::to_text(entry.path().filename());
                if (!text::iends_with(name, ".h")) continue;
                const std::string text = condensed(text::from_latin1(fs::read_file(entry.path())), name);
                if (!text.empty()) fs::write_text(carried / folder / name, text);
            }
        }
        const FolderRead original = read_folder(from);
        const FolderRead ours = read_folder(carried / folder);
        CB_CHECK(original.functions.size() > 500);
        compare(folder + " function", original.functions, ours.functions);
        compare(folder + " structure", original.structures.structs, ours.structures.structs);
        compare(folder + " pointer", original.structures.pointers, ours.structures.pointers);
        const auto rows = [](const std::vector<source::readable::Define>& defines) {
            std::vector<std::string> out;
            for (const auto& d : defines) out.push_back(d.name + "=" + std::to_string(d.value) + " " + d.header);
            return out;
        };
        const std::vector<std::string> a = rows(original.constants), b = rows(ours.constants);
        CB_CHECK(a == b);
        for (const std::string& lost : a)
            if (a.size() != b.size() && std::find(b.begin(), b.end(), lost) == b.end()) std::cerr << "lost: " << lost << "\n";
        if (a != b) {
            const auto [x, y] = std::mismatch(a.begin(), a.end(), b.begin(), b.end());
            std::cerr << folder << " constants: " << a.size() << " and " << b.size() << ", first at " << (x == a.end() ? "the end" : *x) << " / " << (y == b.end() ? "the end" : *y) << "\n";
        }
        std::cerr << folder << ": " << original.functions.size() << " functions, " << a.size() << " constants, " << original.structures.structs.size() << " structures\n";
    }
});

// The names a program's 16-bit calls are written with, on any computer.
CB_TEST("source.shipped_headers.are_enough_for_the_names_of_windows", [] {
    const proto::HeaderFolders folders = proto::HeaderFolders::standard({}, {}, cb::testing::data_path("..").lexically_normal());
    CB_CHECK_EQ(folders.w16.size(), std::size_t{1});
    CB_CHECK_EQ(folders.w32.size(), std::size_t{1});
    const proto::PrototypeTable table(proto::read_headers(folders));
    CB_CHECK_EQ(table.spelling("GLOBALALLOC"), "GlobalAlloc");
    CB_CHECK_EQ(table.spelling("_LOPEN"), "_lopen");
    CB_CHECK_EQ(table.spelling("OUTPUTDEBUGSTRING"), "OutputDebugString");
    const proto::Prototype* lock = table.of("LOCKRESOURCE", proto::Bits::W16);
    CB_CHECK(lock != nullptr);
    if (lock != nullptr) CB_CHECK(!lock->returns.empty() && lock->returns != "void");
});
