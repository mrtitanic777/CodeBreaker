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
    code.resize(code.size() + 12);   // 6C: where the next function's table may be
    for (const Changed& c : changes) code.resize(std::max(code.size(), static_cast<std::size_t>(c.at) + c.bytes.size()));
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
    CB_CHECK_EQ(why({{0x39, {0xEB, 0x00, 0xC3}}}), string("a filter with code of its own"));                 // (nothing in it)
    CB_CHECK_EQ(why({{0x39, {0x8B, 0x00, 0xE2, 0xFC, 0xC3}}}), string("a filter with code of its own"));     // (it counts with ecx)
    CB_CHECK_EQ(why({{0x39, {0x8B, 0x45, 0xE8, 0xC3}}}), string("a filter with code of its own"));           // (the frame's own words)
    CB_CHECK_EQ(why({{0x64, {0, 0, 0, 0}}}), string("a __finally with a __try in it"));
    CB_CHECK_EQ(why({{0x24, {0x8B, 0xD8}}}), string("the number of a __try that nothing says"));   // mov ebx, eax
    CB_CHECK_EQ(why({{0x09, {0x90}}}), string("-"));   // (no frame of this form)
});

// mov [ebp + 8], eax in the __try, mov eax, [ebp + 8] in the handler: the argument's address is given to kKeeps at both ends of the __try
CB_TEST("decompile.try_frames.an_argument_the_try_changes_is_kept", [] {
    cb::fs::ScopedTempDir dir("tries");
    const MadeFrame m = made_of({{0x29, {0x89, 0x45, 0x08}}, {0x49, {0x8B, 0x45, 0x08, 0x90, 0x90}}}, dir.path());
    CB_CHECK(m.shown.refused.empty() && m.shown.frames.contains(m.at));
    if (!m.shown.refused.empty()) return;
    const Bytes all = cb::fs::read_file(dir.path() / "tries.bin");
    const Bytes given{0x8D, 0x85, 0x08, 0x00, 0x00, 0x00, 0x50, 0xE8};   // lea eax, [ebp + 8] / push eax / call kKeeps
    const auto first = std::ranges::search(all, given);
    CB_CHECK(!first.empty() && !std::ranges::search(first.end(), all.end(), given.begin(), given.end()).empty());
    CB_CHECK_EQ(written("  if (iRamc0010004 != 0) {\n    codebreaker_try_keeps((int4)&a1);\n    return g(a1);\n  }\n  a1 = (char *)h(a1);\n  k(a1);\n  codebreaker_try_keeps((int4)&a1);\n  xRamc0010008 = 1;\n  return 0;\n"),
                "  __try {\n    a1 = (char *)h(a1);\n    k(a1);\n    return 0;\n  }\n  __except (1) {\n    return g(a1);\n  }\n");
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

// WINMM's ValidateReadPointer
CB_TEST("decompile.try_frames.whether_it_was_caught_is_the_answer", [] {
    CB_CHECK_EQ(written("  if (iRamc0010004 == 0) {\n    *a1 = 'x';\n    xRamc0010008 = 1;\n  }\n  return (uint4)(iRamc0010004 == 0);\n"), string("no"));   // (asked twice)
    CB_CHECK_EQ(written("  bool bVar1;\n  bVar1 = iRamc0010004 == 0;\n  if (bVar1) {\n    *a1 = 'x';\n    xRamc0010008 = 1;\n  }\n  return (uint4)bVar1;\n"),
                string("  bool bVar1;\n  __try {\n    bVar1 = 1;\n    *a1 = 'x';\n  }\n  __except (1) {\n    bVar1 = 0;\n  }\n  return (uint4)bVar1;\n"));
    CB_CHECK_EQ(written("  return (uint4)(iRamc0010004 == 0);\n"), string("  __try {\n    return 1;\n  }\n  __except (1) {\n    return 0;\n  }\n"));
});

CB_TEST("decompile.try_frames.a_value_the_handler_needs_as_it_was", [] {
    // given where nothing can raise an exception any more
    CB_CHECK_EQ(written("  int4 iVar1;\n  iVar1 = 0;\n  if (iRamc0010004 == 0) {\n    *a1 = 'x';\n    iVar1 = 1;\n  }\n  xRamc0010008 = 1;\n  return iVar1;\n"),
                string("  volatile int4 iVar1;\n  iVar1 = 0;\n  __try {\n    *a1 = 'x';\n    iVar1 = 1;\n  }\n  __except (1) {\n  }\n  return iVar1;\n"));
    // and before something that can
    CB_CHECK_EQ(written("  int4 iVar1;\n  iVar1 = 0;\n  if (iRamc0010004 == 0) {\n    iVar1 = g(a1);\n    *a1 = 'x';\n  }\n  xRamc0010008 = 1;\n  return iVar1;\n"),
                string("  int4 iVar1_before_1;\n  int4 iVar1;\n  iVar1 = 0;\n  iVar1_before_1 = iVar1;\n  __try {\n    iVar1 = g(a1);\n    *a1 = 'x';\n  }\n  __except (1) {\n    iVar1 = iVar1_before_1;\n  }\n  return iVar1;\n"));
});

CB_TEST("decompile.try_frames.a_handler_that_asks_for_the_code", [] {
    CB_CHECK_EQ(written("  if (iRamc0010004 == 0) {\n    *a1 = 'x';\n    xRamc0010008 = 1;\n    return 0;\n  }\n  return f(*(int4 *)*pxRamc0010000);\n"),
                string("  __try {\n    *a1 = 'x';\n    return 0;\n  }\n  __except (1) {\n    return f(_exception_code());\n  }\n"));
    CB_CHECK_EQ(written("  if (iRamc0010004 != 0) {\n    return f(*(int4 *)*pxRamc0010000);\n  }\n  *a1 = 'x';\n  xRamc0010008 = 1;\n  return 0;\n"),
                string("  __try {\n    *a1 = 'x';\n    return 0;\n  }\n  __except (1) {\n    return f(_exception_code());\n  }\n"));
});

// SETUPAPI's SetupDiDeleteDevRegKey, TAPISRV's SendProxyRequest
CB_TEST("decompile.try_frames.a_condition_whose_other_way_is_the_handler", [] {
    CB_CHECK_EQ(written("  int4 iStack_20;\n  if ((iRamc0010004 == 0) && (g(a1) != 0)) {\n    h(a1);\n    iStack_20 = 0;\n  }\n  else {\n    iStack_20 = 0x57;\n  }\n  xRamc0010008 = 1;\n  return iStack_20;\n"),
                string("  int4 iStack_20;\n  __try {\n    if (g(a1) != 0) {\n      h(a1);\n      iStack_20 = 0;\n    }\n    else {\n      iStack_20 = 0x57;\n    }\n  }\n  __except (1) {\n    iStack_20 = 0x57;\n  }\n  return iStack_20;\n"));
    CB_CHECK_EQ(written("  if ((iRamc0010004 != 0) || (g(a1) == 0)) {\n    xRamc0010008 = 1;\n    return 5;\n  }\n  h(a1);\n  xRamc0010008 = 1;\n  return 0;\n"),
                string("  __try {\n    if (g(a1) == 0) {\n      return 5;\n    }\n    h(a1);\n    return 0;\n  }\n  __except (1) {\n    return 5;\n  }\n"));
});

// The kernel's KeEnterKernelDebugger
CB_TEST("decompile.try_frames.a_loop_that_ends_when_it_is_caught", [] {
    CB_CHECK_EQ(written("  while (iRamc0010004 == 0) {\n    g(5);\n    xRamc0010008 = 1;\n  }\n  return 1;\n"),
                string("  while( true ) {\n    __try {\n      g(5);\n    }\n    __except (1) {\n      break;\n    }\n  }\n  return 1;\n"));
});

// a label at the end of a block inside the __try: a jump to it stays inside
CB_TEST("decompile.try_frames.a_label_before_the_end_of_a_block_is_inside", [] {
    CB_CHECK_EQ(written("  if (iRamc0010004 == 0) {\n    do {\n      if (*a1 == 0) {\n        goto again;\n      }\n      g(1);\nagain:;\n    } while (*a1 != 2);\n    xRamc0010008 = 1;\n  }\n  return 1;\n"),
                string("  __try {\n    do {\n      if (*a1 == 0) {\n        goto again;\n      }\n      g(1);\nagain:\n      ;\n    } while (*a1 != 2);\n  }\n  __except (1) {\n  }\n  return 1;\n"));
});

// a jump out of the __try behind its end
CB_TEST("decompile.try_frames.a_jump_behind_the_end_is_done_behind_the_words", [] {
    CB_CHECK_EQ(written("  if (iRamc0010004 == 0) {\n    if (*a1 == 0) {\n      xRamc0010008 = 1;\n      goto out;\n    }\n    xRamc0010008 = 1;\n  }\n  g(1);\nout:\n  return 1;\n"),
                string("  volatile int4 way_out_1;\n  way_out_1 = 0;\n  __try {\n    if (*a1 == 0) {\n      way_out_1 = 1;\n      goto leave_try_1;\n    }\nleave_try_1:\n    ;\n  }\n  __except (1) {\n  }\n"
                       "  if (way_out_1 == 1) {\n    goto out;\n  }\n  g(1);\nout:\n  return 1;\n"));
});

// TAPISRV's EventNotificationThread
CB_TEST("decompile.try_frames.ways_out_that_go_on_behind_the_try", [] {
    CB_CHECK_EQ(written("  if (iRamc0010004 == 0) {\n    if (*a1 == 'x') {\n      xRamc0010008 = 1;\n      g(a1);\n      return 2;\n    }\n    h(a1);\n    xRamc0010008 = 1;\n    k(a1);\n  }\n  return 1;\n"),
                string("  volatile int4 way_out_1;\n  way_out_1 = 0;\n  __try {\n    if (*a1 == 'x') {\n      way_out_1 = 1;\n      goto leave_try_1;\n    }\n    h(a1);\n    way_out_1 = 2;\nleave_try_1:\n    ;\n  }\n"
                       "  __except (1) {\n  }\n  if (way_out_1 == 1) {\n    g(a1);\n    return 2;\n  }\n  if (way_out_1 == 2) {\n    k(a1);\n  }\n  return 1;\n"));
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
    // the handler would find the variable changed
    CB_CHECK_EQ(written("  if (iRamc0010004 == 0) {\n    a1 = a1 + 1;\n    *a1 = 'x';\n    xRamc0010008 = 1;\n    return 0;\n  }\n  return a1;\n"), string("no"));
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

// `code == a || code == b`: jumps among its own code, and the end of another's
CB_TEST("decompile.try_frames.a_filter_may_choose", [] {
    cb::fs::ScopedTempDir dir("tries");
    const auto all = [&](std::initializer_list<Changed> changes) {
        const MadeFrame m = made_of(changes, dir.path());
        CB_CHECK(m.shown.refused.empty());
        CB_CHECK(m.shown.frames.at(m.at).markers.at(0).filters);
        return cb::fs::read_file(dir.path() / "tries.bin");
    };
    // jne / mov eax, [eax] / ret: the jump goes to where its answer is stored
    const Bytes chosen = all({{0x39, {0x75, 0x02, 0x8B, 0x00, 0xC3}}}), chooses{0x0F, 0x85, 2, 0, 0, 0, 0x8B, 0x00, 0xA3};
    CB_CHECK(!std::ranges::search(chosen, chooses).empty());
    // mov eax, [eax] / jmp 6Ch, where there is mov eax, fs:[124h] / ret
    const Bytes shared = all({{0x39, {0x8B, 0x00, 0xEB, 0x2F}}, {0x6C, {0x64, 0xA1, 0x24, 1, 0, 0, 0xC3}}}), goes{0x8B, 0x00, 0xE9, 0, 0, 0, 0, 0x64, 0xA1, 0x24, 1, 0, 0, 0xA3};
    const Bytes joined{0x8B, 0x00, 0x64, 0xA1, 0x24, 1, 0, 0, 0xA3};
    CB_CHECK(!std::ranges::search(shared, goes).empty() || !std::ranges::search(shared, joined).empty());
});

// Two stores of a local with something between them that may raise: the handler finds the first one's value too.
CB_TEST("decompile.try_frames.a_store_that_another_hides_is_kept", [] {
    cb::fs::ScopedTempDir dir("tries");
    // in the __try: jmp 6Ch, where there is mov [ebp - 1Ch], eax / mov al, [eax] / mov [ebp - 1Ch], eax / jmp back; the handler reads [ebp - 1Ch]
    const MadeFrame m = made_of({{0x29, {0xEB, 0x41, 0x90, 0x90, 0x90}}, {0x6C, {0x89, 0x45, 0xE4, 0x8A, 0x00, 0x89, 0x45, 0xE4, 0xEB, 0xB8}}, {0x49, {0x8B, 0x45, 0xE4, 0x90, 0x90}}}, dir.path());
    CB_CHECK(m.shown.refused.empty() && m.shown.frames.contains(m.at));
    const Bytes all = cb::fs::read_file(dir.path() / "tries.bin");
    const Bytes kept{0x89, 0x45, 0xE4, 0x50, 0x51, 0x52, 0x8D, 0x85, 0xE4, 0xFF, 0xFF, 0xFF, 0x50, 0xE8};   // the store / push eax, ecx, edx / lea eax, [ebp - 1Ch] / push eax / call
    CB_CHECK(!std::ranges::search(all, kept).empty());
});

// A function of a few bytes in front of one with a `__try` is not that one.
CB_TEST("decompile.try_frames.a_small_function_in_front_has_no_frame", [] {
    cb::fs::ScopedTempDir dir("tries");
    const MadeFrame m = made_of({{0, {0x33, 0xC0, 0xC2, 4, 0, 0x90}}}, dir.path());   // xor eax, eax / ret 4 / nop, where `mov eax, fs:[0]` was
    CB_CHECK(m.shown.frames.empty() && m.shown.refused.empty());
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
    CB_CHECK_EQ(with("  else {\n    iVar1 = *(int4 *)*pxRamc0010000;\n    iRamc0010008 = g(iVar1);\n    h(iVar1);\n  }\n  return 1;\n"),   // (each entry of a file system of Windows NT)
                before + "  __except (g(_exception_code())) {\n    iVar1 = _exception_code();\n    h(iVar1);\n  }\n  return 1;\n");
    CB_CHECK_EQ(with("  else {\n    iRamc0010008 = (uint4)(*(int4 *)*piRamc0010000 == -5);\n  }\n  return 1;\n"),
                before + "  __except ((uint4)(_exception_code() == -5)) {\n  }\n  return 1;\n");
    // it chooses: a local that is 1 or 0, or the answer itself
    CB_CHECK_EQ(with("  else {\n    if (**piRamc0010000 == 5) {\n      iVar1 = 1;\n    }\n    else {\n      iVar1 = 0;\n    }\n    iRamc0010008 = iVar1;\n    h(1);\n  }\n  return 1;\n"),
                before + "  __except (((_exception_code() == 5) ? 1 : 0)) {\n    h(1);\n  }\n  return 1;\n");
    CB_CHECK_EQ(with("  else {\n    if (a1 == 0) {\n      iRamc0010008 = 1;\n    }\n    else {\n      iRamc0010008 = 0;\n    }\n    h(1);\n  }\n  return 1;\n"),
                before + "  __except ((a1 == 0) ? 1 : 0) {\n    h(1);\n  }\n  return 1;\n");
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
    const Bytes gives{0x8D, 0x85, 0xE4, 0xFF, 0xFF, 0xFF, 0x50, 0xE8};   // lea eax, [ebp - 1Ch] / push eax / call
    CB_CHECK(!std::ranges::search(all, gives).empty());
    // and `mov al, [eax]`, which only asks whether the place can be read
    const Bytes asked{0x50, 0x51, 0x52, 0x0F, 0xB6, 0xC0, 0x50, 0xE8};   // push eax, ecx, edx / movzx eax, al / push eax / call
    CB_CHECK(!std::ranges::search(all, asked).empty());
    CB_CHECK_EQ(written("  if (iRamc0010004 == 0) {\n    " + string(tries::kKeeps) + "((uint4)*(uint1 *)a1);\n    xRamc0010008 = 1;\n    return 1;\n  }\n  return 0;\n"),
                string("  volatile int4 only_read;\n  __try {\n    only_read = (int4)*(uint1 *)a1;\n    return 1;\n  }\n  __except (1) {\n  }\n  return 0;\n"));

    const string keeps(tries::kKeeps);
    CB_CHECK_EQ(written("  int4 iStack_20;\n  iStack_20 = 0;\n  if (iRamc0010004 == 0) {\n    iStack_20 = 1;\n    g(a1);\n    " + keeps + "(&iStack_20);\n    xRamc0010008 = 1;\n  }\n  else {\n    " +
                        keeps + "((int4)&iStack_20);\n    h(iStack_20);\n  }\n  return iStack_20;\n"),
                string("  volatile int4 iStack_20;\n  iStack_20 = 0;\n  __try {\n    iStack_20 = 1;\n    g(a1);\n  }\n  __except (1) {\n    h(iStack_20);\n  }\n  return iStack_20;\n"));
    // a pointer is itself what changes; a global needs no word
    CB_CHECK_EQ(written("  char *pcStack_20;\n  if (iRamc0010004 == 0) {\n    pcStack_20 = g(a1);\n    " + keeps + "(&pcStack_20);\n    xRamc0010008 = 1;\n    return 0;\n  }\n  " + keeps + "(&pcStack_20);\n  " + keeps +
                        "(0);\n  h(pcStack_20);\n  return 1;\n"),
                string("  char * volatile pcStack_20;\n  __try {\n    pcStack_20 = g(a1);\n    return 0;\n  }\n  __except (1) {\n  }\n  h(pcStack_20);\n  return 1;\n"));
    // an argument whose address is given away needs no word; a place in something has no declaration to change
    CB_CHECK_EQ(written("  if (iRamc0010004 == 0) {\n    g(&a1);\n    xRamc0010008 = 1;\n    return 0;\n  }\n  " + keeps + "((int4)&a1);\n  h(a1);\n  return 1;\n"),
                string("  __try {\n    g(&a1);\n    return 0;\n  }\n  __except (1) {\n  }\n  h(a1);\n  return 1;\n"));
    CB_CHECK_EQ(written("  if (iRamc0010004 == 0) {\n    *a1 = 'x';\n    xRamc0010008 = 1;\n    return 0;\n  }\n  " + keeps + "(&sStack_40.f_4);\n  return 1;\n"), string("no"));
});

CB_TEST("decompile.try_frames.a_finally_is_shown_as_part_of_its_function", [] {
    cb::fs::ScopedTempDir dir("tries");
    // call 3Fh / xor eax, eax / jmp; 3Fh: cmp [ebp + 8], 0 / je 48h / inc [ebp - 20h] / 48h: ret; and no filter in the table
    const std::initializer_list<Changed> block{{0x35, {0xE8, 5, 0, 0, 0, 0x33, 0xC0, 0xEB, 0x10, 0x90}},
                                               {0x3F, {0x83, 0x7D, 0x08, 0x00, 0x74, 0x03, 0xFF, 0x45, 0xE0, 0xC3, 0x90, 0x90, 0x90, 0x90, 0x90}},
                                               {0x64, {0, 0, 0, 0}}};
    const MadeFrame m = made_of(block, dir.path());
    CB_CHECK(m.shown.refused.empty());
    const tries::Frame& f = m.shown.frames.at(m.at);
    CB_CHECK(f.finals == std::set<tries::Va>{m.at + 0x3F});
    CB_CHECK_EQ(f.markers.size(), std::size_t{3});
    const auto done = std::ranges::find_if(f.markers, [](const tries::Marker& k) { return k.done; });
    CB_CHECK(done != f.markers.end() && !done->enters && done->level == 0);
    const auto cell = static_cast<std::uint32_t>(done->cell);
    Bytes moved{0x83, 0x7D, 0x08, 0x00, 0x0F, 0x84, 3, 0, 0, 0, 0xFF, 0x45, 0xE0, 0xC7, 0x05};   // ... je, with room for the way / inc / mov [cell], 1 / jmp
    for (int k = 0; k < 4; ++k) moved.push_back(static_cast<std::uint8_t>(cell >> (8 * k)));
    cb::append(moved, Bytes{1, 0, 0, 0, 0xE9});
    const Bytes all = cb::fs::read_file(dir.path() / "tries.bin");
    CB_CHECK(!std::ranges::search(all, moved).empty());

    // one that ends with a jump to an import: jmp dword ptr [bfea2000h], a call and a return
    const MadeFrame away = made_of({{0x35, {0xE8, 5, 0, 0, 0, 0x33, 0xC0, 0xEB, 0x10, 0x90}}, {0x3F, {0xFF, 0x25, 0x00, 0x20, 0xEA, 0xBF, 0x90, 0x90, 0x90}}, {0x64, {0, 0, 0, 0}}}, dir.path());
    CB_CHECK(away.shown.refused.empty());
    const Bytes shown = cb::fs::read_file(dir.path() / "tries.bin"), calls{0xFF, 0x15, 0x00, 0x20, 0xEA, 0xBF, 0xC7, 0x05};
    CB_CHECK(!std::ranges::search(shown, calls).empty());

    // one that the code in front of it runs into, with the address of what is behind it pushed: push 4Eh
    const auto way = static_cast<std::uint32_t>(m.at + 0x4E);
    const auto part = [&](int k) { return static_cast<std::uint8_t>(way >> (8 * k)); };
    const MadeFrame small = made_of({{0x35, {0x90, 0x90, 0x90, 0x90, 0x90, 0x68, part(0), part(1), part(2), part(3)}}, {0x3F, {0xFF, 0x45, 0xE0, 0xC3}}, {0x64, {0, 0, 0, 0}}}, dir.path());
    CB_CHECK(small.shown.refused.empty());
    CB_CHECK(small.shown.frames.at(small.at).finals == std::set<tries::Va>{small.at + 0x3F});

    // one that is called at no place, and one that ends in the middle of its function
    const auto why = [&](std::initializer_list<Changed> changes) {
        const MadeFrame made = made_of(changes, dir.path());
        return made.shown.refused.contains(made.at) ? made.shown.refused.at(made.at) : string("-");
    };
    CB_CHECK_EQ(why({{0x3F, {0x90, 0x90, 0x90, 0xC3}}, {0x64, {0, 0, 0, 0}}}), string("a __finally that nothing but the system calls"));
    CB_CHECK_EQ(why({{0x35, {0xE8, 5, 0, 0, 0, 0x33, 0xC0, 0xEB, 0x10, 0x90}}, {0x3F, {0x90, 0x90, 0x90}}, {0x64, {0, 0, 0, 0}}}), string("a __finally with a __try in it"));
});

// KERNEL32's OpenProfileUserMapping and 61 others of Windows NT 4.0: a `return` in a `__try` with a `__finally`, where the runtime is called to do the `__finally`
CB_TEST("decompile.try_frames.a_return_out_of_a_try_stays_in_it", [] {
    cb::fs::ScopedTempDir dir("tries");
    // in place of `mov [ebp - 4], -1 / xor eax, eax / jmp`: jmp 6Ch, where there is push -1 / lea eax, [ebp - 10h] / push eax / call / add esp, 8 / jmp back
    const MadeFrame m = made_of({{0x2E, {0xEB, 0x3C, 0x90, 0x90, 0x90, 0x90, 0x90}}, {0x6C, {0x6A, 0xFF, 0x8D, 0x45, 0xF0, 0x50, 0xE8, 0x00, 0x01, 0x00, 0x00, 0x83, 0xC4, 0x08, 0xEB, 0xB9}}}, dir.path());
    CB_CHECK(m.shown.refused.empty() && m.shown.frames.contains(m.at));
    const auto& markers = m.shown.frames.at(m.at).markers;
    CB_CHECK(std::ranges::count_if(markers, [](const tries::Marker& k) { return k.unwinds && !k.enters && k.level == 0; }) == 1);

    const tries::Frame one{{{true, 0, 0xC0010000}, {false, 0, 0xC0010008}, {false, 0, 0xC0010010, false, true}, {false, 0, 0xC0010018, false, false, true}}, {-1}, {}};
    const string tail = "    xRamc0010008 = 1;\n  }\n  h(a1);\n  xRamc0010010 = 1;\n  return 1;\n", end = "  }\n  __finally {\n    h(a1);\n  }\n  return 1;\n";
    CB_CHECK_EQ(written("  if (iRamc0010004 == 0) {\n    if (g(a1) == 0) {\n      xRamc0010018 = 1;\n      return 5;\n    }\n    k(a1);\n" + tail, one),
                "  __try {\n    if (g(a1) == 0) {\n      return 5;\n    }\n    k(a1);\n" + end);
    // ... behind the words: done behind the block
    CB_CHECK_EQ(written("  if (iRamc0010004 == 0) {\n    if (g(a1) == 0) {\n      goto out;\n    }\n    k(a1);\n" + tail + "out:\n  xRamc0010018 = 1;\n  return 5;\n", one),
                "  volatile int4 way_out_1;\n  way_out_1 = 0;\n  __try {\n    if (g(a1) == 0) {\n      way_out_1 = 1;\n      goto leave_try_1;\n    }\n    k(a1);\nleave_try_1:\n    ;\n"
                "  }\n  __finally {\n    h(a1);\n  }\n  if (way_out_1 == 1) {\n    goto out;\n  }\n  return 1;\nout:\n  return 5;\n");
    // a way out where the runtime is not called, and something done after it was
    CB_CHECK_EQ(written("  if (iRamc0010004 == 0) {\n    if (g(a1) == 0) {\n      xRamc0010018 = 1;\n      return 5;\n    }\n    if (g(0) == 0) {\n      return 6;\n    }\n" + tail, one), string("no"));
    CB_CHECK_EQ(written("  if (iRamc0010004 == 0) {\n    if (g(a1) == 0) {\n      xRamc0010018 = 1;\n      k(a1);\n      return 5;\n    }\n" + tail, one), string("no"));
});

CB_TEST("decompile.try_frames.a_finally_is_written_with_its_word", [] {
    const tries::Frame one{{{true, 0, 0xC0010000}, {false, 0, 0xC0010008}, {false, 0, 0xC0010010, false, true}}, {-1}, {}};
    const auto said = [&](const char* text, const tries::Frame& frame) { return written(string(text), frame); };
    CB_CHECK_EQ(said("  if (iRamc0010004 == 0) {\n    g(a1);\n    xRamc0010008 = 1;\n  }\n  if (a1 != 0) {\n    h(a1);\n  }\n  xRamc0010010 = 1;\n  return 1;\n", one),
                string("  __try {\n    g(a1);\n  }\n  __finally {\n    if (a1 != 0) {\n      h(a1);\n    }\n  }\n  return 1;\n"));
    // a value from the __try is there behind the __finally: an exception goes no further
    CB_CHECK_EQ(said("  if (iRamc0010004 == 0) {\n    iVar1 = g(a1);\n    xRamc0010008 = 1;\n  }\n  h(a1);\n  xRamc0010010 = 1;\n  return iVar1;\n", one),
                string("  __try {\n    iVar1 = g(a1);\n  }\n  __finally {\n    h(a1);\n  }\n  return iVar1;\n"));
    // the way of an exception, asked for first
    CB_CHECK_EQ(said("  if (iRamc0010004 != 0) {\n    goto last;\n  }\n  g(a1);\n  xRamc0010008 = 1;\nlast:\n  h(a1);\n  xRamc0010010 = 1;\n  return 1;\n", one),
                string("  __try {\n    g(a1);\n  }\n  __finally {\n    h(a1);\n  }\n  return 1;\n"));
    // the block would find the variable as it was before; a return from inside; no end of the block
    CB_CHECK_EQ(said("  if (iRamc0010004 == 0) {\n    iVar1 = g(a1);\n    k(a1);\n    xRamc0010008 = 1;\n  }\n  h(iVar1);\n  xRamc0010010 = 1;\n  return 1;\n", one), string("no"));
    CB_CHECK_EQ(said("  if (iRamc0010004 == 0) {\n    if (*a1 == 0) {\n      return 2;\n    }\n    xRamc0010008 = 1;\n  }\n  h(a1);\n  xRamc0010010 = 1;\n  return 1;\n", one), string("no"));
    CB_CHECK_EQ(said("  if (iRamc0010004 == 0) {\n    g(a1);\n    xRamc0010008 = 1;\n  }\n  h(a1);\n  return 1;\n", one), string("no"));
});

CB_TEST("decompile.try_frames.a_function_that_leaves_its_try_in_several_places_has_one_finally", [] {
    const tries::Frame one{{{true, 0, 0xC0010000}, {false, 0, 0xC0010008}, {false, 0, 0xC0010010, false, true}}, {-1}, {}};
    const auto said = [&](const string& text) { return written(text, one); };
    const string way = "h(a1);\n    xRamc0010010 = 1;\n    return iVar1;\n  }\n";
    const string start = "  if (iRamc0010004 != 0) {\n    " + way + "  iVar1 = g(a1);\n  if (iVar1 == 0) {\n    xRamc0010008 = 1;\n    ";
    const string rest = "  iVar1 = k(a1);\n  xRamc0010008 = 1;\n  h(a1);\n  xRamc0010010 = 1;\n  return iVar1;\n";
    CB_CHECK_EQ(said(start + way + rest),
                string("  __try {\n    iVar1 = g(a1);\n    if (iVar1 == 0) {\n      goto leave_try_1;\n    }\n    iVar1 = k(a1);\nleave_try_1:\n    ;\n  }\n  __finally {\n    h(a1);\n  }\n  return iVar1;\n"));
    // what gives a local its value between the end and the block; another block than the exception's, and another return
    CB_CHECK(said(start + "iVar1 = 7;\n    " + way + rest).find("      iVar1 = 7;\n      goto leave_try_1;\n") != string::npos);
    CB_CHECK_EQ(said(start + "h(a2);\n    xRamc0010010 = 1;\n    return iVar1;\n  }\n" + rest), string("no"));
    CB_CHECK_EQ(said(start + "h(a1);\n    xRamc0010010 = 1;\n    return 3;\n  }\n" + rest), string("no"));
    // the block itself ends in two places, and asks how it was reached
    CB_CHECK_EQ(said("  if (iRamc0010004 == 0) {\n    g(a1);\n    xRamc0010008 = 1;\n  }\n  if (_abnormal_termination(0x13818) == 0) {\n    xRamc0010010 = 1;\n    return 1;\n  }\n  h(a1);\n  xRamc0010010 = 1;\n  return 1;\n"),
                string("  __try {\n    g(a1);\n  }\n  __finally {\n    if (_abnormal_termination() == 0) {\n      goto leave_finally_1;\n    }\n    h(a1);\nleave_finally_1:\n    ;\n  }\n  return 1;\n"));
});

CB_TEST("decompile.try_frames.the_next_functions_table_is_not_its_own", [] {
    cb::fs::ScopedTempDir dir("tries");
    const auto at = static_cast<std::uint32_t>(made_of({}, dir.path()).at) + 0x35;   // (code of this function, as the code of a `__finally`)
    const auto part = [&](int k) { return static_cast<std::uint8_t>(at >> (8 * k)); };
    const MadeFrame m = made_of({{0x6C, {0xFF, 0xFF, 0xFF, 0xFF, 0, 0, 0, 0, part(0), part(1), part(2), part(3)}}}, dir.path());
    CB_CHECK(m.shown.refused.empty());
    CB_CHECK(m.shown.frames.at(m.at).enclosing == std::vector<int>{-1});
});

CB_TEST("decompile.try_frames.a_handler_that_goes_on_at_the_end_of_its_try", [] {
    // (`goto last`, where `last` is the last of the __try: behind the words)
    CB_CHECK_EQ(written("  if (iRamc0010004 != 0) {\n    iVar1 = 5;\n    goto last;\n  }\n  if (a1 == 0) goto last;\n  g(a1);\nlast:\n  xRamc0010008 = 1;\n  h(a1);\n  return 0;\n"),
                string("  __try {\n    if (a1 == 0) {\n      goto last;\n    }\n    g(a1);\nlast:\n    ;\n  }\n  __except (1) {\n    iVar1 = 5;\n  }\n  h(a1);\n  return 0;\n"));
});

CB_TEST("decompile.try_frames.what_a_try_and_its_handler_both_end_with", [] {
    CB_CHECK_EQ(written("  if ((iRamc0010004 == 0) && (*a1 == 2)) {\n    g(a1);\n    xRamc0010008 = 1;\n    return 1;\n  }\n  error(5);\n  xRamc0010008 = 1;\n  return 0;\n"),
                string("  __try {\n    if (*a1 == 2) {\n      g(a1);\n      return 1;\n    }\n    error(5);\n    return 0;\n  }\n  __except (1) {\n    error(5);\n    return 0;\n  }\n"));
});

CB_TEST("decompile.try_frames.a_variable_given_in_a_condition_behind_the_try", [] {
    const auto said = [](const string& condition) { return written("  if (iRamc0010004 == 0) {\n    v = g(a1);\n    *a1 = v;\n  }\n  xRamc0010008 = 1;\n  if (" + condition + ") {\n    h(a1);\n  }\n  return 0;\n"); };
    CB_CHECK(said("(*a1 == 0) && (v = g(a1), v != 0)").starts_with("  __try {"));
    CB_CHECK_EQ(said("(*a1 == 0) && (v = g(v), v != 0)"), string("no"));
    CB_CHECK_EQ(said("((*a1 == 0) || (v = g(a1), v != 0)) && (v != 1)"), string("no"));
});

CB_TEST("decompile.try_frames.a_filter_with_a_value_of_its_own", [] {
    const tries::Frame one{{{true, 0, 0xC0010000, true}, {false, 0, 0xC0010010}}, {-1}};
    const string begins = "  if (iRamc0010004 == 0) {\n    iVar1 = g(a1);\n  }\n  else {\n    iVar1 = allows(*(int4 *)*pxRamc0010000);\n    uRamc0010008 = (uint4)((char)iVar1 != 0);\n";
    CB_CHECK_EQ(written(begins + "    iVar1 = 0;\n  }\n  xRamc0010010 = 1;\n  return iVar1;\n", one),
                string("  __try {\n    iVar1 = g(a1);\n  }\n  __except ((uint4)((char)(allows(_exception_code())) != 0)) {\n    iVar1 = 0;\n  }\n  return iVar1;\n"));
    CB_CHECK_EQ(written(begins + "  }\n  xRamc0010010 = 1;\n  return iVar1;\n", one), string("no"));   // (the value is not there behind the __except)
});

CB_TEST("decompile.try_frames.jumps_and_codes_around_a_try", [] {
    // (a jump out of it is made behind the words)
    CB_CHECK_EQ(written("  if (iRamc0010004 == 0) {\n    if (*a1 == 0) {\n      xRamc0010008 = 1;\n      goto out;\n    }\n    g(a1);\n    xRamc0010008 = 1;\n  }\n  else {\n    h(a1);\n  }\n  k(a1);\nout:\n  return 1;\n"),
                string("  volatile int4 way_out_1;\n  way_out_1 = 0;\n  __try {\n    if (*a1 == 0) {\n      way_out_1 = 1;\n      goto leave_try_1;\n    }\n    g(a1);\nleave_try_1:\n    ;\n  }\n  __except (1) {\n    h(a1);\n  }\n  if (way_out_1 == 1) {\n    goto out;\n  }\n  k(a1);\nout:\n  return 1;\n"));
    // (and needs no number when it goes to what follows anyway)
    CB_CHECK_EQ(written("  if (iRamc0010004 == 0) {\n    if (*a1 == 0) {\n      xRamc0010008 = 1;\n      goto out;\n    }\n    g(a1);\n    xRamc0010008 = 1;\n  }\nout:\n  return 1;\n"),
                string("  __try {\n    if (*a1 == 0) {\n      goto leave_try_1;\n    }\n    g(a1);\nleave_try_1:\n    ;\n  }\n  __except (1) {\n  }\nout:\n  return 1;\n"));
    // NETAPI32 of Windows NT 4.0 asks again when the server is an old one
    CB_CHECK_EQ(written("  while (iRamc0010004 != 0) {\n    if (*(int4 *)*pxRamc0010000 != 0x6bf) {\n      h(*(int4 *)*pxRamc0010000);\n      goto done;\n    }\n  }\n  g(a1);\ndone:\n  xRamc0010008 = 1;\n  k(a1);\n  return 1;\n"),
                string("  while( true ) {\n    __try {\n      g(a1);\ndone:\n      ;\n    }\n    __except (1) {\n      if (_exception_code() != 0x6bf) {\n        h(_exception_code());\n        goto done_end;\n      }\n      continue;\n      goto after_try_1;\n    }\ndone_end:\n    k(a1);\n    return 1;\nafter_try_1:\n    ;\n  }\n"));
    // (only the handler can ask for the code of the exception)
    CB_CHECK_EQ(written("  do {\n    if (iRamc0010004 == 0) {\n      g(a1);\n      xRamc0010008 = 1;\n      return 1;\n    }\n  } while (*(int4 *)*pxRamc0010000 == 0x6bf);\n  h(*(int4 *)*pxRamc0010000);\n  return 0;\n"),
                string("  int4 exception_code_1;\n  do {\n    __try {\n      g(a1);\n      return 1;\n    }\n    __except (1) {\n      exception_code_1 = _exception_code();\n    }\n  } while (exception_code_1 == 0x6bf);\n  h(exception_code_1);\n  return 0;\n"));
    CB_CHECK_EQ(written("  if (iRamc0010004 == 0) {\n    g(a1);\n    xRamc0010008 = 1;\n  }\n  else {\n    h(a1);\n  }\n  k(*(int4 *)*pxRamc0010000);\n  return 0;\n"),
                string("  int4 exception_code_1;\n  __try {\n    g(a1);\n  }\n  __except (1) {\n    exception_code_1 = _exception_code();\n    h(a1);\n  }\n  k(exception_code_1);\n  return 0;\n"));
    // (the handler goes on behind it, too)
    CB_CHECK_EQ(written("  if (iRamc0010004 != 0) {\n    h(a1);\n  }\n  g(a1);\n  xRamc0010008 = 1;\n  return 1;\n"),
                string("  __try {\n    g(a1);\n  }\n  __except (1) {\n    h(a1);\n  }\n  return 1;\n"));
    // (one `case` ends where the next begins: Explorer's StartMenu_BkgThread)
    CB_CHECK_EQ(written("  if (iRamc0010004 == 0) {\n    while (*a1 == 0) {\n      switch(a1[1]) {\n      case 1:\n        g(a1);\n        break;\n      default:\n        goto out;\n      case 2:\n        g(a1);\n        xRamc0010008 = 1;\n        k(a1);\n        return 0;\n      case 3:\n        g(a1);\n        xRamc0010008 = 1;\n        k(a1);\n        return 2;\n      }\n    }\nout:\n    xRamc0010008 = 1;\n  }\n  else {\n    h(a1);\n  }\n  return 1;\n"),
                string("  volatile int4 way_out_1;\n  way_out_1 = 0;\n  __try {\n    while (*a1 == 0) {\n      switch(a1[1]) {\n        case 1:\n        g(a1);\n        break;\n        default:\n        goto out;\n        case 2:\n        g(a1);\n        way_out_1 = 1;\n        goto leave_try_1;\n        case 3:\n        g(a1);\n        way_out_1 = 2;\n        goto leave_try_1;\n      }\n    }\nout:\nleave_try_1:\n    ;\n  }\n  __except (1) {\n    h(a1);\n  }\n  if (way_out_1 == 1) {\n    k(a1);\n    return 0;\n  }\n  if (way_out_1 == 2) {\n    k(a1);\n    return 2;\n  }\n  return 1;\n"));
    // (a read that only asks whether there is memory, made one with a later read: nothing would be guarded)
    CB_CHECK_EQ(written("  if (iRamc0010004 != 0) {\n    h(a1);\n  }\n  xRamc0010008 = 1;\n  return 1;\n"), string("no"));
});

CB_TEST("decompile.try_frames.loops_are_read", [] {
    CB_CHECK_EQ(written("  if (iRamc0010004 == 0) {\n    for (p = *(int4 **)(a1 + 6); a1 - p != -0xc;\n        p = (int4 *)*p) {\n      g(p);\n    }\n    while( true ) {\n      g(p);\n    }\n  }\n  xRamc0010008 = 1;\n  return 0;\n"),
                string("  __try {\n    for (p = *(int4 **)(a1 + 6); a1 - p != -0xc; p = (int4 *)*p) {\n      g(p);\n    }\n    while( true ) {\n      g(p);\n    }\n  }\n  __except (1) {\n  }\n  return 0;\n"));
});

CB_TEST("decompile.try_frames.a_try_inside_a_condition", [] {
    // the __try begins between two conditions, however they are grouped
    CB_CHECK_EQ(written("  if (((a1 != 0) && (iRamc0010004 == 0)) && ((*a1 == 4 && (a1[1] == 5)))) {\n    *a1 = 0;\n  }\n  xRamc0010008 = 1;\n  return 0;\n"),
                string("  if (a1 != 0) {\n    __try {\n      if ((*a1 == 4) && (a1[1] == 5)) {\n        *a1 = 0;\n      }\n    }\n    __except (1) {\n    }\n  }\n  return 0;\n"));
    // what its handler does is done for another reason too
    CB_CHECK_EQ(written("  if ((a1 == 0) || (iRamc0010004 != 0)) {\n    iVar1 = 1;\n  }\n  else {\n    *a1 = 'x';\n    xRamc0010008 = 1;\n    iVar1 = 0;\n  }\n  return iVar1;\n"),
                string("  if (a1 == 0) {\n    iVar1 = 1;\n  }\n  else {\n    __try {\n      *a1 = 'x';\n      iVar1 = 0;\n    }\n    __except (1) {\n      iVar1 = 1;\n    }\n  }\n  return iVar1;\n"));
    // an `else` that both a handler and a condition lead to is done for both
    CB_CHECK_EQ(written("  if ((iRamc0010004 == 0) && (*a1 == 4)) {\n    xRamc0010008 = 1;\n    return 0;\n  }\n  else {\n    h(1);\n  }\n  return 1;\n"),
                string("  __try {\n    if (*a1 == 4) {\n      return 0;\n    }\n    else {\n      h(1);\n    }\n  }\n  __except (1) {\n    h(1);\n  }\n  return 1;\n"));
});

CB_TEST("decompile.try_frames.locals_in_the_frame_s_structure", [] {
    const string keeps(tries::kKeeps);
    CB_CHECK_EQ(written("  struct { int4 iStack_20; code * pcStack_10; xunknown4 xStack_8; } _f;   /* locals */\n  _f.xStack_8 = 0xffffffff;\n  _f.pcStack_10 = (code *)sub_1;\n  _f.iStack_20 = 0;\n"
                        "  if (iRamc0010004 == 0) {\n    _f.iStack_20 = g(a1);\n  }\n  else {\n    " + keeps + "((int4)&_f.iStack_20);\n  }\n  " + keeps +
                        "((int4)&_f.iStack_20);\n  xRamc0010008 = 1;\n  return _f.iStack_20;\n"),
                string("  volatile struct { int4 iStack_20; code * pcStack_10; xunknown4 xStack_8; } _f;   /* locals */\n  _f.iStack_20 = 0;\n"
                       "  __try {\n    _f.iStack_20 = g(a1);\n  }\n  __except (1) {\n  }\n  return _f.iStack_20;\n"));
});
