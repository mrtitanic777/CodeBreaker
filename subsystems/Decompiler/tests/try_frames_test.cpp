// Tests of decompile/try_frames.hpp: a small function with a `__try`, written over one of lz32.dll's, and C as the back end writes it with markers.
#include "decompile/try_frames.hpp"

#include <algorithm>
#include <initializer_list>
#include <set>
#include <string>
#include <vector>

#include "core/fs.hpp"
#include "core/testing.hpp"
#include "formats/pe.hpp"

namespace tries = cb::decompile::tries;
namespace pe = cb::formats::pe;
using cb::Bytes;
using std::string;

namespace {

struct Changed {
    std::size_t at;
    std::initializer_list<std::uint8_t> bytes;
};

struct MadeFrame {
    tries::Shown shown;
    tries::Va at = 0;
    std::set<tries::Va> inside;
};

// int f(char *p) { __try { *p; } __except (1) { return 1; } return 0; }, with some of its bytes changed
MadeFrame made_of(std::initializer_list<Changed> changes, const std::filesystem::path& folder) {
    Bytes file = cb::fs::read_file(cb::testing::data_path("formats/testdata/lz32.dll"));
    const pe::Image image = pe::Image::parse(file);
    const std::uint32_t rva = image.exports().front().rva;
    const std::uint32_t at = static_cast<std::uint32_t>(image.header().image_base) + rva;
    Bytes code{0x64, 0xA1, 0, 0, 0, 0, 0x55, 0x8B, 0xEC, 0x6A, 0xFF, 0x68, 0, 0, 0, 0, 0x68, 0, 0, 0, 0, 0x50, 0x64, 0x89, 0x25, 0, 0, 0, 0,   // the frame
               0x83, 0xEC, 0x08, 0x53, 0x89, 0x65, 0xE8, 0x33, 0xDB,                                                                          // ... xor ebx, ebx
               0x89, 0x5D, 0xFC, 0x8B, 0x45, 0x08, 0x8A, 0x00, 0xC7, 0x45, 0xFC, 0xFF, 0xFF, 0xFF, 0xFF,                                      // 26: mov [ebp - 4], ebx ...
               0x33, 0xC0, 0xEB, 0x15, 0xB8, 1, 0, 0, 0, 0xC3,                                                                                // 39: the filter
               0x8B, 0x65, 0xE8, 0xC7, 0x45, 0xFC, 0xFF, 0xFF, 0xFF, 0xFF, 0xB8, 1, 0, 0, 0,                                                  // 3F: the handler
               0x8B, 0x4D, 0xF0, 0x64, 0x89, 0x0D, 0, 0, 0, 0, 0x5B, 0x8B, 0xE5, 0x5D, 0xC2, 4, 0, 0x90, 0xFF, 0xFF, 0xFF, 0xFF};             // 4E; 60: the table
    CB_CHECK_EQ(code.size(), std::size_t{0x64});
    const auto word = [](std::uint32_t v) { return Bytes{static_cast<std::uint8_t>(v), static_cast<std::uint8_t>(v >> 8), static_cast<std::uint8_t>(v >> 16), static_cast<std::uint8_t>(v >> 24)}; };
    std::ranges::copy(word(at + 0x60), code.begin() + 0x0C);
    std::ranges::copy(word(at), code.begin() + 0x11);
    cb::append(code, word(at + 0x39));
    cb::append(code, word(at + 0x3F));
    for (const Changed& c : changes) std::ranges::copy(c.bytes, code.begin() + static_cast<std::ptrdiff_t>(c.at));
    std::ranges::copy(code, file.begin() + static_cast<std::ptrdiff_t>(image.file_offset(rva).value()));
    const std::vector<tries::Va> functions{static_cast<tries::Va>(at)};
    const pe::Image made = pe::Image::parse(file);
    return {tries::show(made, functions, folder), static_cast<tries::Va>(at), tries::inside(made, static_cast<tries::Va>(at))};
}

const tries::Frame kOne{{{true, 0, 0xC0010000}, {false, 0, 0xC0010008}}, {-1}};

string body(const string& s) { return "int4 f(char *a1)\n\n{\n" + s + "}"; }
string written(const string& s, const tries::Frame& frame = kOne) {
    const auto got = tries::written(body(s), frame);
    if (!got) return "no";
    return got->substr(string("int4 f(char *a1)\n\n{\n").size(), got->size() - string("int4 f(char *a1)\n\n{\n").size() - 1);
}

}  // namespace

CB_TEST("decompile.try_frames.a_frame_is_shown_as_markers", [] {
    cb::fs::ScopedTempDir dir("tries");
    const MadeFrame m = made_of({}, dir.path());
    CB_CHECK(m.shown.refused.empty());
    CB_CHECK(m.inside == (std::set<tries::Va>{m.at + 0x39, m.at + 0x3F}));   // (its filter and its handler)
    const tries::Frame& f = m.shown.frames.at(m.at);
    CB_CHECK_EQ(f.markers.size(), std::size_t{2});
    CB_CHECK(f.markers[0].enters && f.markers[0].level == 0 && !f.markers[1].enters && f.markers[1].level == 0);
    CB_CHECK(f.enclosing == std::vector<int>{-1});
    CB_CHECK_EQ(f.markers[1].cell, f.markers[0].cell + 8);
    CB_CHECK(!m.shown.lines.empty() && m.shown.lines[0].starts_with("bytes\t"));
    // where the __try begins: cmp [cell + 4], 0 / jnz handler / mov eax, [ebp + 8] / jmp back
    const Bytes all = cb::fs::read_file(dir.path() / "tries.bin");
    const Bytes begins{0x00, 0x0F, 0x85}, moved{0x8B, 0x45, 0x08, 0xE9};
    CB_CHECK(!std::ranges::search(all, begins).empty() && !std::ranges::search(all, moved).empty());
});

CB_TEST("decompile.try_frames.what_cannot_be_shown_is_left_alone", [] {
    cb::fs::ScopedTempDir dir("tries");
    const auto why = [&](std::initializer_list<Changed> changes) {
        const MadeFrame m = made_of(changes, dir.path());
        CB_CHECK(m.shown.frames.empty() && m.shown.lines.empty());
        return m.shown.refused.contains(m.at) ? m.shown.refused.at(m.at) : string("-");
    };
    CB_CHECK_EQ(why({{0x39, {0xEB, 0x00, 0xC3}}}), string("a filter with code of its own"));                 // (a jump in it)
    CB_CHECK_EQ(why({{0x39, {0x8B, 0x45, 0xE8, 0xC3}}}), string("a filter with code of its own"));           // (the frame's own words)
    CB_CHECK_EQ(why({{0x64, {0, 0, 0, 0}}}), string("a __finally"));
    // mov [ebp + 8], eax in the __try, mov eax, [ebp + 8] in the handler: an argument
    CB_CHECK_EQ(why({{0x29, {0x89, 0x45, 0x08}}, {0x49, {0x8B, 0x45, 0x08, 0x90, 0x90}}}), string("its handler uses a local that its __try changes"));
    CB_CHECK_EQ(why({{0x24, {0x8B, 0xD8}}}), string("the number of a __try that nothing says"));   // mov ebx, eax
    CB_CHECK_EQ(why({{0x09, {0x90}}}), string("-"));   // (no frame of this form)
});

CB_TEST("decompile.try_frames.markers_are_written_as_try_and_except", [] {
    // a return from inside, and what is behind
    CB_CHECK_EQ(written("  if (iRamc0010004 == 0) {\n    *a1 = 'x';\n    xRamc0010008 = 1;\n    return 0;\n  }\n  return 1;\n"),
                string("  __try {\n    *a1 = 'x';\n    return 0;\n  }\n  __except (1) {\n  }\n  return 1;\n"));
    // the handler asked for first
    CB_CHECK_EQ(written("  if (iRamc0010004 != 0) {\n    return 1;\n  }\n  *a1 = 'x';\n  xRamc0010008 = 1;\n  return 0;\n"),
                string("  __try {\n    *a1 = 'x';\n    return 0;\n  }\n  __except (1) {\n    return 1;\n  }\n"));
    // the __try is part of a condition
    CB_CHECK_EQ(written("  if ((a1 != 0) && (iRamc0010004 == 0)) {\n    *a1 = 'x';\n    xRamc0010008 = 1;\n    return 0;\n  }\n  return 1;\n"),
                string("  if (a1 != 0) {\n    __try {\n      *a1 = 'x';\n      return 0;\n    }\n    __except (1) {\n    }\n  }\n  return 1;\n"));
});

CB_TEST("decompile.try_frames.what_follows_the_try_is_not_in_it", [] {
    // the handler goes on to a return of its own
    CB_CHECK_EQ(written("  if (iRamc0010004 == 0) {\n    *a1 = 'x';\n    xRamc0010008 = 1;\n    g(a1);\n    return 0;\n  }\n  return 1;\n"),
                string("  __try {\n    *a1 = 'x';\n  }\n  __except (1) {\n    return 1;\n  }\n  g(a1);\n  return 0;\n"));
    // both go on to the same place
    CB_CHECK_EQ(written("  if (iRamc0010004 == 0) {\n    *a1 = 'x';\n    xRamc0010008 = 1;\n    g(a1);\n  }\n  h();\n  return 1;\n"),
                string("  __try {\n    *a1 = 'x';\n  }\n  __except (1) {\n    goto after_try_1;\n  }\n  g(a1);\nafter_try_1:\n  ;\n  h();\n  return 1;\n"));
});

CB_TEST("decompile.try_frames.a_try_that_c_cannot_say_is_not_written", [] {
    // a call behind the end of the __try, in the middle of it
    CB_CHECK_EQ(written("  if (iRamc0010004 == 0) {\n    if (*a1 == 0) {\n      xRamc0010008 = 1;\n      g(a1);\n      return 0;\n    }\n    xRamc0010008 = 1;\n  }\n  return 1;\n"), string("no"));
    // the handler would find the variable changed
    CB_CHECK_EQ(written("  if (iRamc0010004 == 0) {\n    a1 = a1 + 1;\n    *a1 = 'x';\n    xRamc0010008 = 1;\n    return 0;\n  }\n  return a1;\n"), string("no"));
    // a jump out of it
    CB_CHECK_EQ(written("  if (iRamc0010004 == 0) {\n    if (*a1 == 0) {\n      xRamc0010008 = 1;\n      goto out;\n    }\n    xRamc0010008 = 1;\n  }\n  g(1);\nout:\n  return 1;\n"), string("no"));
    // a marker where none can stand
    CB_CHECK_EQ(written("  if (iRamc0010004 == 0) {\n    *a1 = 'x';\n    g(xRamc0010008 = 1);\n  }\n  return 1;\n"), string("no"));
});

CB_TEST("decompile.try_frames.a_filter_is_shown_before_its_handler", [] {
    cb::fs::ScopedTempDir dir("tries");
    // the filter: mov eax, [ebp - 14h] / mov eax, [eax] / ret
    const MadeFrame m = made_of({{0x39, {0x8B, 0x45, 0xEC, 0x8B, 0x00, 0xC3}}}, dir.path());
    CB_CHECK(m.shown.refused.empty());
    const tries::Frame& f = m.shown.frames.at(m.at);
    CB_CHECK_EQ(f.markers.size(), std::size_t{2});
    CB_CHECK(f.markers[0].enters && f.markers[0].filters && !f.markers[1].filters);
    CB_CHECK_EQ(f.markers[1].cell, f.markers[0].cell + 16);
    const auto cell = static_cast<std::uint32_t>(f.markers[0].cell);
    const auto word = [](std::uint32_t v) { return Bytes{static_cast<std::uint8_t>(v), static_cast<std::uint8_t>(v >> 8), static_cast<std::uint8_t>(v >> 16), static_cast<std::uint8_t>(v >> 24)}; };
    Bytes asks{0x8B, 0x05};   // mov eax, [cell] / mov eax, [eax] / mov [cell + 8], eax / jmp handler
    cb::append(asks, word(cell));
    cb::append(asks, Bytes{0x8B, 0x00, 0xA3});
    cb::append(asks, word(cell + 8));
    asks.push_back(0xE9);
    const Bytes all = cb::fs::read_file(dir.path() / "tries.bin");
    CB_CHECK(!std::ranges::search(all, asks).empty());
});

CB_TEST("decompile.try_frames.a_filter_is_written_as_the_except_s_expression", [] {
    const tries::Frame filters{{{true, 0, 0xC0010000, true}, {false, 0, 0xC0010010}}, {-1}};
    const auto with = [&](const string& handler) {
        return written("  if (iRamc0010004 == 0) {\n    *a1 = 'x';\n    xRamc0010010 = 1;\n    return 0;\n  }\n" + handler, filters);
    };
    const string before = "  __try {\n    *a1 = 'x';\n    return 0;\n  }\n";
    // what the filter is told goes to a function
    CB_CHECK_EQ(with("  else {\n    iRamc0010008 = g(iRamc0010000);\n    h(1);\n  }\n  return 1;\n"), before + "  __except (g((int4)_exception_info())) {\n    h(1);\n  }\n  return 1;\n");
    CB_CHECK_EQ(with("  else {\n    k(2);\n    iRamc0010008 = g(iRamc0010000);\n  }\n  return 1;\n"), before + "  __except (k(2),g((int4)_exception_info())) {\n  }\n  return 1;\n");
    // the code is kept for the handler, which asks for it itself; or compared
    CB_CHECK_EQ(with("  else {\n    iVar1 = **(int4 **)iRamc0010000;\n    iRamc0010008 = 1;\n    h(iVar1);\n  }\n  return 1;\n"),
                before + "  __except (1) {\n    iVar1 = _exception_code();\n    h(iVar1);\n  }\n  return 1;\n");
    CB_CHECK_EQ(with("  else {\n    iRamc0010008 = (uint4)(*(int4 *)*piRamc0010000 == -5);\n  }\n  return 1;\n"),
                before + "  __except ((uint4)(_exception_code() == -5)) {\n  }\n  return 1;\n");
    // anything else that it is told, a local given a value, an answer that is not there
    CB_CHECK_EQ(with("  else {\n    iRamc0010008 = 1;\n    h(iRamc0010000);\n  }\n  return 1;\n"), string("no"));
    CB_CHECK_EQ(with("  else {\n    iVar1 = g(1);\n    iRamc0010008 = 1;\n    h(iVar1);\n  }\n  return 1;\n"), string("no"));
    CB_CHECK_EQ(with("  else {\n    h(1);\n  }\n  return 1;\n"), string("no"));
});

CB_TEST("decompile.try_frames.a_local_the_handler_uses_is_kept", [] {
    cb::fs::ScopedTempDir dir("tries");
    // mov [ebp - 1Ch], eax in the __try, mov eax, [ebp - 1Ch] in the handler
    const MadeFrame m = made_of({{0x29, {0x89, 0x45, 0xE4}}, {0x49, {0x8B, 0x45, 0xE4, 0x90, 0x90}}}, dir.path());
    CB_CHECK(m.shown.refused.empty() && m.shown.frames.contains(m.at));
    CB_CHECK(m.shown.lines.back().starts_with("F\t") && m.shown.lines.back().ends_with(string(tries::kKeeps) + "\t4"));
    const Bytes all = cb::fs::read_file(dir.path() / "tries.bin");
    const Bytes gives{0x50, 0x51, 0x52, 0x8D, 0x85, 0xE4, 0xFF, 0xFF, 0xFF, 0x50, 0xE8};   // push eax, ecx, edx / lea eax, [ebp - 1Ch] / push eax / call
    CB_CHECK(!std::ranges::search(all, gives).empty());

    const string keeps(tries::kKeeps);
    CB_CHECK_EQ(written("  int4 iStack_20;\n  iStack_20 = 0;\n  if (iRamc0010004 == 0) {\n    iStack_20 = 1;\n    g(a1);\n    " + keeps + "(&iStack_20);\n    xRamc0010008 = 1;\n  }\n  else {\n    " +
                        keeps + "((int4)&iStack_20);\n    h(iStack_20);\n  }\n  return iStack_20;\n"),
                string("  volatile int4 iStack_20;\n  iStack_20 = 0;\n  __try {\n    iStack_20 = 1;\n    g(a1);\n  }\n  __except (1) {\n    h(iStack_20);\n  }\n  return iStack_20;\n"));
    // a pointer is itself what changes; a global needs no word
    CB_CHECK_EQ(written("  char *pcStack_20;\n  if (iRamc0010004 == 0) {\n    pcStack_20 = g(a1);\n    " + keeps + "(&pcStack_20);\n    xRamc0010008 = 1;\n    return 0;\n  }\n  " + keeps + "(&pcStack_20);\n  " + keeps +
                        "(0);\n  h(pcStack_20);\n  return 1;\n"),
                string("  char * volatile pcStack_20;\n  __try {\n    pcStack_20 = g(a1);\n    return 0;\n  }\n  __except (1) {\n  }\n  h(pcStack_20);\n  return 1;\n"));
    // an argument, and a place in something, have no declaration to change
    CB_CHECK_EQ(written("  if (iRamc0010004 == 0) {\n    *a1 = 'x';\n    xRamc0010008 = 1;\n    return 0;\n  }\n  " + keeps + "(&a1);\n  return 1;\n"), string("no"));
    CB_CHECK_EQ(written("  if (iRamc0010004 == 0) {\n    *a1 = 'x';\n    xRamc0010008 = 1;\n    return 0;\n  }\n  " + keeps + "(&sStack_40.f_4);\n  return 1;\n"), string("no"));
});

CB_TEST("decompile.try_frames.a_try_inside_a_condition", [] {
    // the __try begins between two conditions, however they are grouped
    CB_CHECK_EQ(written("  if (((a1 != 0) && (iRamc0010004 == 0)) && ((*a1 == 4 && (a1[1] == 5)))) {\n    *a1 = 0;\n  }\n  xRamc0010008 = 1;\n  return 0;\n"),
                string("  if (a1 != 0) {\n    __try {\n      if ((*a1 == 4) && (a1[1] == 5)) {\n        *a1 = 0;\n      }\n    }\n    __except (1) {\n    }\n  }\n  return 0;\n"));
    // what its handler does is done for another reason too
    CB_CHECK_EQ(written("  if ((a1 == 0) || (iRamc0010004 != 0)) {\n    iVar1 = 1;\n  }\n  else {\n    *a1 = 'x';\n    xRamc0010008 = 1;\n    iVar1 = 0;\n  }\n  return iVar1;\n"),
                string("  if (a1 == 0) {\n    iVar1 = 1;\n  }\n  else {\n    __try {\n      *a1 = 'x';\n      iVar1 = 0;\n    }\n    __except (1) {\n      iVar1 = 1;\n    }\n  }\n  return iVar1;\n"));
    // an `else` that both a handler and a condition lead to is not taken apart
    CB_CHECK_EQ(written("  if ((iRamc0010004 == 0) && (*a1 == 4)) {\n    xRamc0010008 = 1;\n    return 0;\n  }\n  else {\n    h(1);\n  }\n  return 1;\n"), string("no"));
});

CB_TEST("decompile.try_frames.locals_in_the_frame_s_structure", [] {
    const string keeps(tries::kKeeps);
    CB_CHECK_EQ(written("  struct { int4 iStack_20; code * pcStack_10; xunknown4 xStack_8; } _f;   /* locals */\n  _f.xStack_8 = 0xffffffff;\n  _f.pcStack_10 = (code *)sub_1;\n  _f.iStack_20 = 0;\n"
                        "  if (iRamc0010004 == 0) {\n    _f.iStack_20 = g(a1);\n  }\n  else {\n    " + keeps + "((int4)&_f.iStack_20);\n  }\n  " + keeps +
                        "((int4)&_f.iStack_20);\n  xRamc0010008 = 1;\n  return _f.iStack_20;\n"),
                string("  volatile struct { int4 iStack_20; code * pcStack_10; xunknown4 xStack_8; } _f;   /* locals */\n  _f.iStack_20 = 0;\n"
                       "  __try {\n    _f.iStack_20 = g(a1);\n  }\n  __except (1) {\n  }\n  return _f.iStack_20;\n"));
});
