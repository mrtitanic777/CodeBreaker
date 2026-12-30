// The scripts that CodeBreaker writes for rebuilt modules (--module): names in quotes, each memory word written out, texts as Latin-1 or UTF-8.
#include "build/rc/command.hpp"

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/testing.hpp"

namespace rc = cb::build::rc;

namespace {

struct Made {
    cb::Bytes res;          // in 32 bits without the empty resource at the beginning
    std::string said;
    int exit_code = 0;
};

Made made(std::string_view script, std::vector<std::string> switches = {}, std::map<std::string, cb::Bytes> files = {}) {
    const bool is_32 = !switches.empty();
    files["m.rc"] = cb::to_bytes(script);
    const rc::Host host{[&](const std::string& name) -> std::optional<cb::Bytes> {
                            const auto at = files.find(name);
                            return at == files.end() ? std::nullopt : std::optional(at->second);
                        },
                        [&](const std::string& name, cb::ByteView bytes) {
                            files[name] = cb::Bytes(bytes.begin(), bytes.end());
                            return true;
                        },
                        {}};
    switches.insert(switches.begin(), "--module");
    switches.insert(switches.end(), {"-r", "m.rc"});
    const rc::Ran ran = rc::run_command(switches, is_32, host);
    Made out{files["m.res"], ran.out, ran.exit_code};
    constexpr std::ptrdiff_t kEmptyResource = 32;
    if (is_32 && !out.res.empty()) out.res.erase(out.res.begin(), out.res.begin() + kEmptyResource);
    return out;
}

// The one resource of a 16-bit script, behind its header.
cb::Bytes body(std::string_view script) {
    constexpr std::size_t kHeader = 12;
    const Made m = made(script);
    CB_CHECK_EQ(m.said, "");
    return m.res.size() < kHeader ? cb::Bytes() : cb::Bytes(m.res.begin() + kHeader, m.res.end());
}

bool has(const cb::Bytes& all, std::u16string_view text) {
    std::string bytes;
    for (const char16_t c : text) bytes.append({static_cast<char>(c & 0xFF), static_cast<char>(c >> 8)});
    return std::string(cb::as_text(all)).find(bytes) != std::string::npos;
}

}  // namespace

CB_TEST("rc.of_a_module_strings_sixteen_to_a_resource", [] {
    cb::Bytes expected = {0xFF, 6, 0, 0xFF, 2, 0, 0x30, 0x10, 20, 0, 0, 0, 0, 4, 'a', '"', 'b', '\n'};
    expected.resize(expected.size() + 14);
    CB_CHECK(made("/* texts */\nSTRINGTABLE LOADONCALL MOVEABLE DISCARDABLE PURE\nBEGIN\n  17, \"a\"\"b\\012\"\nEND\n").res == expected);
});

CB_TEST("rc.of_a_module_menus_keys_and_dialogs", [] {
    CB_CHECK(body("1 MENU\nBEGIN\n  POPUP \"F\", GRAYED\n  BEGIN\n    MENUITEM \"X\", 5\n    MENUITEM SEPARATOR\n  END\nEND\n") ==
             (cb::Bytes{0, 0, 0, 0, 0x91, 0, 'F', 0, 0, 0, 5, 0, 'X', 0, 0x80, 0, 0, 0, 0}));
    CB_CHECK(body("1 ACCELERATORS\nBEGIN\n  65, 7, ASCII\n  112, 8, VIRTKEY, SHIFT\nEND\n") == (cb::Bytes{0, 65, 0, 7, 0, 0x85, 112, 0, 8, 0}));
    CB_CHECK(body("1 DIALOG 1, 2, 3, 4\nSTYLE 0x80000000L\nFONT 8, \"H\"\nBEGIN\n  CONTROL \"T\", 9, \"BUTTON\", 0x00000001L | NOT 0x10000000L, 5, 6, 7, 8\nEND\n") ==
             (cb::Bytes{0x40, 0, 0, 0x80, 1, 1, 0, 2, 0, 3, 0, 4, 0, 0, 0, 0, 8, 0, 'H', 0, 5, 0, 6, 0, 7, 0, 8, 0, 9, 0, 1, 0, 0, 0x40, 0x80, 'T', 0, 0}));
});

CB_TEST("rc.of_a_module_names_and_kinds_keep_their_letters", [] {
    CB_CHECK(made("\"n\" 300 PRELOAD FIXED IMPURE \"res/x.bin\"\n", {}, {{"res/x.bin", {1, 2}}}).res == (cb::Bytes{0xFF, 0x2C, 1, 'n', 0, 0x40, 0, 2, 0, 0, 0, 1, 2}));
});

CB_TEST("rc.of_a_module_the_font_of_a_dialog_has_a_character_set", [] {
    const Made m = made("LANGUAGE 0x09, 0x01\n1 DIALOGEX 0, 0, 9, 9\nSTYLE 0x80000000L\nFONT 8, \"H\", 400, 1, 204\nBEGIN\nEND\n", {"-c", "28591"});
    CB_CHECK_EQ(m.said, "");
    CB_CHECK(std::string(cb::as_text(m.res)).find(std::string("\x08\0\x90\x01\x01\xCCH\0\0\0", 10)) != std::string::npos);
});

CB_TEST("rc.of_a_module_texts_are_latin_1_or_utf_8", [] {
    CB_CHECK(has(made("STRINGTABLE\nBEGIN\n  1, \"\\222\\351\"\nEND\n", {"-c", "28591"}).res, u"\x02\x92\xE9"));
    CB_CHECK(has(made("STRINGTABLE\nBEGIN\n  1, \"\xE2\x82\xAC\xC3\xA9\"\nEND\n", {"-c", "65001"}).res, u"\x02\x20AC\xE9"));
    // (the size of a value counts characters, not the bytes of UTF-8)
    const Made version = made("1 VERSIONINFO\nBEGIN\n  BLOCK \"StringFileInfo\"\n  BEGIN\n    BLOCK \"040904B0\"\n    BEGIN\n      VALUE \"K\", \"\xC2\xA9 A\"\n    END\n  END\nEND\n", {"-c", "65001"});
    CB_CHECK(has(version.res, u"\x04\x01K\0"));
});

CB_TEST("rc.of_a_module_a_fault_has_its_line", [] {
    const Made m = made("\n1 BITMAP \"a.bmp\"\n");
    CB_CHECK(m.exit_code != 0 && m.res.empty());
    CB_CHECK(m.said.find("(2) : ") != std::string::npos);
});
