// own_resources_test.cpp -- our compiler for the resource scripts of 16-bit modules: the bytes of each kind.
#include "build/own_resources.hpp"

#include <string>
#include <string_view>

#include "core/testing.hpp"

namespace own = cb::build::own_resources;

namespace {

std::optional<cb::Bytes> no_file(const std::string&) { return std::nullopt; }

// The one resource of a script, behind its size.
cb::Bytes body(std::string_view script, std::size_t header) {
    const own::Compiled made = own::compile(script, no_file);
    CB_CHECK_EQ(made.log, "");
    if (!made.res || made.res->size() < header) return {};
    return cb::Bytes(made.res->begin() + static_cast<std::ptrdiff_t>(header), made.res->end());
}

}  // namespace

CB_TEST("own_resources.strings_sixteen_to_a_resource", [] {
    const own::Compiled made = own::compile("/* texts */\nSTRINGTABLE LOADONCALL MOVEABLE DISCARDABLE PURE\nBEGIN\n  17, \"a\\\"\"b\\012\"\nEND\n", no_file);
    CB_CHECK(!made.res);   // (\" ends no text: the writer says "" for a quote)
    const own::Compiled good = own::compile("STRINGTABLE LOADONCALL MOVEABLE DISCARDABLE PURE\nBEGIN\n  17, \"a\"\"b\\012\"\nEND\n", no_file);
    CB_CHECK(good.res.has_value());
    if (!(good.res.has_value())) return;
    cb::Bytes expected = {0xFF, 6, 0, 0xFF, 2, 0, 0x30, 0x10, 20, 0, 0, 0, 0, 4, 'a', '"', 'b', '\n'};
    expected.resize(expected.size() + 14);
    CB_CHECK(*good.res == expected);
});

CB_TEST("own_resources.menus_keys_and_dialogs", [] {
    CB_CHECK(body("1 MENU\nBEGIN\n  POPUP \"F\", GRAYED\n  BEGIN\n    MENUITEM \"X\", 5\n    MENUITEM SEPARATOR\n  END\nEND\n", 12) ==
             (cb::Bytes{0, 0, 0, 0, 0x91, 0, 'F', 0, 0, 0, 5, 0, 'X', 0, 0x80, 0, 0, 0, 0}));
    CB_CHECK(body("1 ACCELERATORS\nBEGIN\n  65, 7, ASCII\n  112, 8, VIRTKEY, SHIFT\nEND\n", 12) == (cb::Bytes{0, 65, 0, 7, 0, 0x85, 112, 0, 8, 0}));
    CB_CHECK(body("1 DIALOG 1, 2, 3, 4\nSTYLE 0x80000000L\nFONT 8, \"H\"\nBEGIN\n  CONTROL \"T\", 9, \"BUTTON\", 0x00000001L | NOT 0x10000000L, 5, 6, 7, 8\nEND\n", 12) ==
             (cb::Bytes{0x40, 0, 0, 0x80, 1, 1, 0, 2, 0, 3, 0, 4, 0, 0, 0, 0, 8, 0, 'H', 0, 5, 0, 6, 0, 7, 0, 8, 0, 9, 0, 1, 0, 0, 0x40, 0x80, 'T', 0, 0}));
});

CB_TEST("own_resources.files_and_icons_and_cursors_numbered_together", [] {
    const auto read = [](const std::string& name) -> std::optional<cb::Bytes> {
        if (name == "res/x.bin") return cb::Bytes{1, 2};
        if (name != "res/i.ico" && name != "res/c.cur") return std::nullopt;
        cb::Bytes file = {0, 0, static_cast<std::uint8_t>(name == "res/i.ico" ? 1 : 2), 0, 1, 0, 32, 32, 2, 0, 3, 0, 4, 0, 16, 0, 0, 0, 22, 0, 0, 0};
        const cb::Bytes image = {40, 0, 0, 0, 32, 0, 0, 0, 64, 0, 0, 0, 1, 0, 1, 0};
        file.insert(file.end(), image.begin(), image.end());
        return file;
    };
    const own::Compiled raw = own::compile("\"n\" 300 PRELOAD FIXED IMPURE \"res/x.bin\"\n", read);
    CB_CHECK(raw.res.has_value());
    if (!(raw.res.has_value())) return;
    CB_CHECK(*raw.res == (cb::Bytes{0xFF, 0x2C, 1, 'n', 0, 0x40, 0, 2, 0, 0, 0, 1, 2}));
    const own::Compiled images = own::compile("1 ICON \"res/i.ico\"\n1 CURSOR \"res/c.cur\"\n", read);
    CB_CHECK(images.res.has_value());
    if (!(images.res.has_value())) return;
    const cb::Bytes& res = *images.res;
    CB_CHECK(res.size() == 12 + 16 + 12 + 20 + 12 + 20 + 12 + 20);
    if (!(res.size() == 12 + 16 + 12 + 20 + 12 + 20 + 12 + 20)) return;
    CB_CHECK_EQ(int(res[1]), 3);          // the icon's image, the first
    CB_CHECK_EQ(int(res[4]), 1);
    CB_CHECK_EQ(int(res[60 + 1]), 1);     // the cursor's, the second
    CB_CHECK_EQ(int(res[60 + 4]), 2);
    CB_CHECK_EQ(int(res[60 + 12]), 3);    // (it begins with the place that points)
    CB_CHECK_EQ(int(res[92 + 12 + 18]), 2);
});

CB_TEST("own_resources.what_is_not_known_is_refused_with_its_line", [] {
    CB_CHECK_EQ(own::compile("1 BITMAP \"a.bmp\"\n", no_file).log, "(1): Error! the file a.bmp is not there");
    CB_CHECK_EQ(own::compile("\n1 VERSIONINFO\nBEGIN\nEND\n", no_file).log, "(2): Error! the statement VERSIONINFO is not known");
    CB_CHECK_EQ(own::compile("1 DIALOG 0, 0, 9, 9\nBEGIN\n  PUSHBUTTON \"a\", 1, 0, 0, 9, 9\nEND\n", no_file).log, "(3): Error! CONTROL is expected");
});
