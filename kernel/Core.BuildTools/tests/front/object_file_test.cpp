// What the linker keeps once of several files (build/front/object_file.hpp).
#include <string>

#include "build/front/object_file.hpp"
#include "core/testing.hpp"

using namespace cb::build::front;

CB_TEST("front_object_file.what_is_kept_once_in_omf", [] {
    using Kind = ObjectFile::Section::Kind;
    ObjectFile f;
    f.source = "a.cpp";
    f.sections = {{"_TEXT", "CODE", Kind::Code, 2, false, false, false, {0xE8, 0, 0, 0xC3}, 0, {{1, ObjectFile::Reference::Kind::Relative16, 1, -1}}, {}},
                  {"_DATA", "DATA", Kind::Data, 2, true, false, false, {}, 0, {}, {}},
                  {"_TEXT", "CODE", Kind::Code, 2, false, true, false, {0x33, 0xC0, 0xC3}, 0, {}, {}}};
    ObjectFile::Symbol caller, once;
    caller.name = "caller";
    caller.kind = once.kind = ObjectFile::Symbol::Kind::Defined;
    caller.is_function = once.is_function = true;
    caller.section = 0;
    once.name = "once";
    once.section = 2;
    f.symbols = {caller, once};
    const auto text = [&] {
        const std::vector<std::uint8_t> b = f.as_omf();
        return std::string(b.begin(), b.end());
    };
    // As Microsoft C++ 1.52c writes them: any of them, in segment 1 for near code, wherever there is room for far code.
    const auto has = [&](std::initializer_list<int> bytes) {
        std::string s;
        for (const int b : bytes) s += static_cast<char>(b);
        return text().find(s) != std::string::npos;
    };
    CB_CHECK(has({0xC2, 13, 0, 0, 0x10, 0, 0, 0, 0, 0, 1, 7, 0x33, 0xC0, 0xC3}));
    CB_CHECK(has({0xBC, 3, 0, 7, 0}));
    CB_CHECK(has({0x84, 1, 0x56, 1}));          // the call reaches it by its name
    f.symbols[1].is_far = true;
    CB_CHECK(has({0xC2, 11, 0, 0, 0x11, 2, 0, 0, 0, 7, 0x33, 0xC0, 0xC3}));
});
