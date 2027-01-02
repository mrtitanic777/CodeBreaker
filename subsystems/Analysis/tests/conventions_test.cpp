// Tests of the calling-convention pass: the facts it works out for the hand-assembled sample program (each read against the
// machine code), the facts of fifteen real modules of the Windows 95 corpus against what the pass answered when it was
// cbanalyze.dll's conventions.cc (every function's fact by a digest of its document, the counts, the report lines, the groups
// of identical functions and the bridge layer; testdata/<module>.conventions.json), the document a fact becomes, and the rows the fact table keeps of a report.
//
// Notes:
//   * A function whose returns pop different amounts, equally often, takes the smaller; none of the 15 modules has one.
//   * The names of the 16/32-bit bridge APIs, the callback names and the printf-like imports are matched by code, not by
//     std::regex; the patterns are the same.
#include "analyze/conventions.hpp"

#include <format>
#include <sstream>

#include <nlohmann/json.hpp>

#include "analyze/call_graph.hpp"
#include "analyze/golden_image.hpp"
#include "analyze/test_image.hpp"
#include "core/crypto.hpp"
#include "core/json.hpp"
#include "core/testing.hpp"

namespace {

using namespace cb::analyze;
using cb::Json;
namespace cv = cb::analyze::conventions;

void expect(bool ok, const std::string& what) {
    cb::testing::count_check();
    if (!ok) cb::testing::record_failure(__FILE__, __LINE__, what);
}

std::string document(const cv::Fact& f) { return facts::to_text(cv::to_value(f)); }

// The sample program, analysed.
struct Analysed {
    test::Sample sample;
    Image image{sample.spec()};
    call_graph::Graph graph;
    cv::Facts facts;
    Analysed() {
        image.discover();
        graph = call_graph::build(image);
        facts = cv::functions(image, graph);
    }
    const cv::Fact& at(Va va) const { return facts.at(va); }
};

}  // namespace

// ---- the sample program --------------------------------------------------------------------------------------------------

CB_TEST("analyze.conventions.an_argument_slot_the_code_reads_gives_the_argument_count", [] {
    Analysed a;
    const cv::Fact& c = a.at(a.sample.C);
    // C: mov eax,[esp+4] ... ret: it reads one argument slot, four bytes at +0; the caller cleans up (cdecl)
    CB_CHECK(c.convention == "cdecl");
    CB_CHECK(c.removes == 0);
    CB_CHECK(c.arg_slots == (std::map<std::int64_t, std::int64_t>{{0, 4}}));
    CB_CHECK(c.args == 1);
    CB_CHECK(c.arg_source == "frame");
    CB_CHECK(!c.frame);
    CB_CHECK(c.shape == cv::Shape::Leaf);
});

CB_TEST("analyze.conventions.callers_that_clean_up_give_the_argument_count_away", [] {
    Analysed a;
    // A pushes two arguments, calls B and adds 8 to esp: B takes two
    const cv::Fact& b = a.at(a.sample.B);
    CB_CHECK(b.convention == "cdecl");
    CB_CHECK(b.args == 2);
    CB_CHECK(b.arg_source == "callers");
    // B is `xor eax,eax; ret`: a function that returns the constant 0 (and nothing else uses its result): a flag
    CB_CHECK(b.shape == cv::Shape::Constant);
    CB_CHECK(b.constant == 0);
    CB_CHECK(b.result == cv::ResultKind::Flag);
    // H is `ret`: empty; I and J call it without cleaning up anything: no arguments, as the callers say
    const cv::Fact& h = a.at(a.sample.H);
    CB_CHECK(h.shape == cv::Shape::Empty);
    CB_CHECK(h.args == 0);
    CB_CHECK(h.arg_source == "callers");
});

CB_TEST("analyze.conventions.a_frame_a_tail_jump_and_a_function_that_never_returns", [] {
    Analysed a;
    const cv::Fact& entry = a.at(a.sample.A);
    CB_CHECK(entry.frame);                       // push ebp; mov ebp,esp
    CB_CHECK(entry.saved.empty());               // (ebp is the frame, not a saved register)
    CB_CHECK(entry.shape == cv::Shape::Calls);
    CB_CHECK(entry.result == cv::ResultKind::Value);   // it returns what B returned
    // D calls itself and then jumps to B: it has no return of its own, so no convention; the jump is a tail call to B
    const cv::Fact& d = a.at(a.sample.D);
    CB_CHECK(!d.convention.has_value());
    CB_CHECK(!d.removes.has_value());
    CB_CHECK(d.tail_calls == std::vector<std::string>{"401020"});   // (named by address: nothing named B)
});

namespace {

// A 32-bit program of the given functions, each at its address (a function ends where the next begins).
Image program(const test::Asm& code, std::initializer_list<Va> starts, Va end) {
    ImageSpec spec;
    spec.kind = ImageKind::Pe;
    spec.bits = 32;
    spec.flat = true;
    Span span;
    span.va = 0x401000;
    span.data = code.bytes();
    span.executable = true;
    span.initialised = static_cast<Va>(span.data.size());
    spec.spans = {span};
    std::vector<Va> all(starts);
    for (std::size_t i = 0; i < all.size(); ++i) spec.functions.emplace_back(all[i], i + 1 < all.size() ? all[i + 1] : end);
    spec.roots = {all.front()};
    return Image(std::move(spec));
}

}  // namespace

CB_TEST("analyze.conventions.a_function_whose_callers_remove_different_amounts_takes_a_variable_argument_list", [] {
    // V: push ebp; mov ebp,esp; lea eax,[ebp+0xC]; pop ebp; ret  -- takes the address of an argument slot
    // C1 calls it with two arguments (add esp,8), C2 with three (add esp,12)
    test::Asm a(0x401000);
    a.raw({0x55, 0x8B, 0xEC, 0x8D, 0x45, 0x0C, 0x5D, 0xC3}).pad_to(0x401010);
    a.raw({0x6A, 0x01, 0x6A, 0x02}).call(0x401000).raw({0x83, 0xC4, 0x08}).ret().pad_to(0x401020);
    a.raw({0x6A, 0x01, 0x6A, 0x02, 0x6A, 0x03}).call(0x401000).raw({0x83, 0xC4, 0x0C}).ret().pad_to(0x401030);
    Image image = program(a, {0x401000, 0x401010, 0x401020}, 0x401030);
    image.discover();
    const cv::Facts facts = cv::functions(image, call_graph::build(image));
    const cv::Fact& v = facts.at(0x401000);
    CB_CHECK(v.variadic);
    CB_CHECK(v.args == 2);   // at least the smaller of what the callers remove, in words
    CB_CHECK(v.arg_source == "callers (at least)");
    CB_CHECK(v.convention == "cdecl");
    CB_CHECK(v.frame);
    CB_CHECK(document(v).find("\"variadic\": true") != std::string::npos);
    // one caller alone is not enough to say so
    test::Asm b(0x401000);
    b.raw({0x55, 0x8B, 0xEC, 0x8D, 0x45, 0x0C, 0x5D, 0xC3}).pad_to(0x401010);
    b.raw({0x6A, 0x01, 0x6A, 0x02}).call(0x401000).raw({0x83, 0xC4, 0x08}).ret().pad_to(0x401020);
    Image once = program(b, {0x401000, 0x401010}, 0x401020);
    once.discover();
    CB_CHECK(!cv::functions(once, call_graph::build(once)).at(0x401000).variadic);
});

CB_TEST("analyze.conventions.a_float_instruction_on_an_argument_slot", [] {
    // F: push ebp; mov ebp,esp; fld qword [ebp+8]; pop ebp; ret -- reads an eight-byte argument and leaves it on the float stack
    test::Asm a(0x401000);
    a.raw({0x55, 0x8B, 0xEC, 0xDD, 0x45, 0x08, 0x5D, 0xC3}).pad_to(0x401010);
    Image image = program(a, {0x401000}, 0x401010);
    image.discover();
    const cv::Fact f = cv::functions(image, call_graph::build(image)).at(0x401000);
    CB_CHECK_EQ(f.float_instructions, std::int64_t{1});
    CB_CHECK((f.float_args == std::vector<std::int64_t>{0}));
    CB_CHECK(f.result == cv::ResultKind::Float);
    CB_CHECK((f.arg_slots == std::map<std::int64_t, std::int64_t>{{0, 8}}));
    CB_CHECK(f.args == 2);   // an eight-byte slot is two words
    CB_CHECK(f.arg_source == "frame");
    CB_CHECK(document(f).find("\"float_args\": [0]") != std::string::npos);
});

// A C++ function goes on behind its `catch`, which only the runtime enters: it is read to its return, and takes its object in ECX.
CB_TEST("analyze.conventions.a_function_with_a_catch_goes_on_behind_it", [] {
    const auto fact = [](std::uint8_t catches) {
        test::Asm a(0x401000);
        // push ebp / mov ebp, esp / push -1 / push 401026h / mov eax, fs:[0] / push eax / mov [ebp-10h], ecx / jmp 40101Fh
        a.raw({0x55, 0x8B, 0xEC, 0x6A, 0xFF, 0x68, 0x26, 0x10, 0x40, 0x00, 0x64, 0xA1, 0, 0, 0, 0, 0x50, 0x89, 0x4D, 0xF0, 0xEB, 0x09});
        a.raw({0x83, 0xC4, 0x04, 0xB8, 0x1F, 0x10, 0x40, 0x00, 0xC3});             // 401016h, the catch: add esp, 4 / mov eax, 40101Fh / ret
        a.raw({0x8B, 0x45, 0xF0, 0xC9, 0xC2, 0x04, 0x00});                         // 40101Fh: mov eax, [ebp-10h] / leave / ret 4
        a.raw({0xB8, 0x80, 0x10, 0x40, 0x00, 0xE9, 0x40, 0, 0, 0}).pad_to(0x401070);   // 401026h: mov eax, its facts / jmp the runtime
        a.raw({0xC3}).pad_to(0x401080);
        a.raw({0x20, 0x05, 0x93, 0x19, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0xA0, 0x10, 0x40, 0}).pad_to(0x4010A0);   // no state, one `try`
        a.raw({0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, catches, 0, 0, 0, 0xC0, 0x10, 0x40, 0}).pad_to(0x4010C0);
        a.raw({0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x16, 0x10, 0x40, 0}).pad_to(0x4010E0);
        Image image = program(a, {0x401000, 0x401016, 0x401026, 0x401070}, 0x401071);
        image.discover();
        return cv::functions(image, call_graph::build(image)).at(0x401000);
    };
    const cv::Fact whole = fact(1);
    CB_CHECK(whole.convention == "thiscall");
    CB_CHECK(whole.args == 1);
    CB_CHECK(!fact(0).args.has_value());   // (its facts do not name what comes next: another function, and no return is seen)
});

// So does a C function behind the question and the block of its `__except`, which its frame's table holds: with its return it has its arguments.
CB_TEST("analyze.conventions.a_function_with_an_except_goes_on_behind_it", [] {
    const auto fact = [](std::uint8_t block) {
        test::Asm a(0x401000);
        // mov eax, fs:[0] / push ebp / mov ebp, esp / push -1 / push 401080h / push 401070h / push eax / mov eax, [ebp+14h] / jmp 401023h
        a.raw({0x64, 0xA1, 0, 0, 0, 0, 0x55, 0x8B, 0xEC, 0x6A, 0xFF, 0x68, 0x80, 0x10, 0x40, 0x00, 0x68, 0x70, 0x10, 0x40, 0x00, 0x50, 0x8B, 0x45, 0x14, 0xEB, 0x08});
        a.raw({0x33, 0xC0, 0x40, 0xC3});                       // 40101Bh, the question: xor eax, eax / inc eax / ret
        a.raw({0x8B, 0x65, 0xE8, 0x90});                       // 40101Fh, the block: mov esp, [ebp-18h]
        a.raw({0x8B, 0xE5, 0x5D, 0xC3}).pad_to(0x401030);      // 401023h: mov esp, ebp / pop ebp / ret
        a.raw({0x6A, 1, 0x6A, 2, 0x6A, 3, 0x6A, 4}).call(0x401000).raw({0x83, 0xC4, 0x10, 0xC3}).pad_to(0x401070);   // a call with four arguments
        a.raw({0xC3}).pad_to(0x401080);
        a.raw({0xFF, 0xFF, 0xFF, 0xFF, 0x1B, 0x10, 0x40, 0, block, 0x10, 0x40, 0}).pad_to(0x4010A0);   // one row
        Image image = program(a, {0x401000, 0x40101B, 0x40101F, 0x401030, 0x401070}, 0x401071);
        image.discover();
        return cv::functions(image, call_graph::build(image)).at(0x401000);
    };
    const cv::Fact whole = fact(0x1F);
    CB_CHECK(whole.convention == "cdecl");
    CB_CHECK(whole.args == 4);
    CB_CHECK(!fact(0x00).args.has_value());   // (a row whose block is the function itself is none: what comes next is another function)
});

// Code made without optimisation loads EAX right before it jumps to the end for `return x;`: a function that comes there without gives nothing back.
CB_TEST("analyze.conventions.the_code_shows_that_a_function_gives_nothing_back", [] {
    const auto nothing = [](std::vector<std::uint8_t> body, std::vector<std::uint8_t> end = {0xC9, 0xC3}) {   // push ebp / mov ebp, esp / body / leave / ret
        std::vector<std::uint8_t> code = {0x55, 0x8B, 0xEC};
        code.insert(code.end(), body.begin(), body.end());
        code.insert(code.end(), end.begin(), end.end());
        test::Asm a(0x401000);
        for (const std::uint8_t b : code) a.raw({b});
        a.pad_to(0x401080);
        Image image = program(a, {0x401000}, 0x401080);
        image.discover();
        return cv::gives_nothing_back(image.function(0x401000));
    };
    CB_CHECK(!nothing({0x33, 0xC0, 0xE9, 0, 0, 0, 0}));                                       // xor eax, eax / jmp the next place: return 0;
    CB_CHECK(nothing({0x8B, 0x45, 0xFC, 0x89, 0x45, 0xF8, 0xE9, 0, 0, 0, 0}));                // mov eax, [ebp-4] / mov [ebp-8], eax / jmp: a = b;
    CB_CHECK(nothing({0x83, 0x7D, 0xFC, 0x00, 0x74, 0x03, 0x8B, 0x45, 0xFC, 0xE9, 0, 0, 0, 0}));   // ... / je the jump / mov eax, [ebp-4] / jmp: one way comes there without
    CB_CHECK(!nothing({0xE8, 0x73, 0, 0, 0, 0x83, 0xC4, 0x04, 0xE9, 0, 0, 0, 0}));            // call / add esp, 4 / jmp: `return f(x);` or `f(x);`
    CB_CHECK(!nothing({0x8B, 0x45, 0xFC, 0x89, 0x45, 0xF8}));                                 // (optimised code has no such jump, and says nothing)
    const std::vector<std::uint8_t> by_eax = {0x8B, 0x45, 0xF4, 0x64, 0xA3, 0, 0, 0, 0, 0xC9, 0xC3}, by_ecx = {0x8B, 0x4D, 0xF4, 0x64, 0x89, 0x0D, 0, 0, 0, 0, 0xC9, 0xC3};
    CB_CHECK(nothing({0x90}, by_eax));                                                        // mov eax, [ebp-0Ch] / mov fs:[0], eax / leave / ret
    CB_CHECK(!nothing({0x90}, by_ecx));
    // optimised: mov eax, fs:[0] / push ebp / mov ebp, esp / ... / mov eax, [ebp-0Ch] / pop esi / mov fs:[0], eax / mov esp, ebp / pop ebp / ret
    const auto optimised = [](std::uint8_t chain) {
        test::Asm a(0x401000);
        for (const int b : {0x64, 0xA1, 0, 0, 0, 0, 0x55, 0x8B, 0xEC, 0x56, 0x90}) a.raw({b});
        if (chain == 0) for (const int b : {0x8B, 0x45, 0xF4, 0x5E, 0x64, 0xA3, 0, 0, 0, 0}) a.raw({b});
        else for (const int b : {0x8B, 0x4D, 0xF4, 0x5E, 0x64, 0x89, 0x0D, 0, 0, 0, 0}) a.raw({b});
        for (const int b : {0x8B, 0xE5, 0x5D, 0xC3}) a.raw({b});
        a.pad_to(0x401080);
        Image image = program(a, {0x401000}, 0x401080);
        image.discover();
        return cv::gives_nothing_back(image.function(0x401000));
    };
    CB_CHECK(optimised(0));
    CB_CHECK(!optimised(1));   // (by ECX: EAX may be the result)
});

CB_TEST("analyze.conventions.unoptimised_code_shows_the_variable_a_result_was_kept_in", [] {
    const auto made = [](std::vector<std::uint8_t> body) {   // push ebp / mov ebp, esp / sub esp, 4 / push ebx, esi, edi / body / pop edi, esi, ebx / leave / ret
        std::vector<std::uint8_t> code = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x04, 0x53, 0x56, 0x57};
        code.insert(code.end(), body.begin(), body.end());
        for (const int b : {0x5F, 0x5E, 0x5B, 0xC9, 0xC3}) code.push_back(static_cast<std::uint8_t>(b));
        test::Asm a(0x401000);
        for (const std::uint8_t b : code) a.raw({b});
        a.pad_to(0x401080);
        Image image = program(a, {0x401000}, 0x401080);
        image.discover();
        return std::pair(cv::returned_variables(image.function(0x401000)), cv::gives_nothing_back(image.function(0x401000)));
    };
    // mov eax, [ebp+8] / mov [ebp-4], eax / mov eax, [ebp-4] / jmp the next place: r = a; return r;
    const auto kept = made({0x8B, 0x45, 0x08, 0x89, 0x45, 0xFC, 0x8B, 0x45, 0xFC, 0xE9, 0, 0, 0, 0});
    CB_CHECK(!kept.second);
    CB_CHECK(kept.first.size() == 1 && kept.first[0].kept && kept.first[0].bytes == 4 && !kept.first[0].first);
    // mov word [ebp-4], 0 / mov eax, [ebp+8] / mov [ebp-4], ax / mov ax, [ebp-4] / jmp: short r = 0; r = a; return r;
    const auto narrow = made({0x66, 0xC7, 0x45, 0xFC, 0, 0, 0x8B, 0x45, 0x08, 0x66, 0x89, 0x45, 0xFC, 0x66, 0x8B, 0x45, 0xFC, 0xE9, 0, 0, 0, 0});
    CB_CHECK(!narrow.second);
    CB_CHECK(narrow.first.size() == 1 && narrow.first[0].kept && narrow.first[0].bytes == 2 && narrow.first[0].first == std::int64_t{0});
    // (the variable is read before: it is one of the function's own)
    CB_CHECK(made({0x8B, 0x45, 0xFC, 0x89, 0x45, 0xFC, 0x8B, 0x45, 0xFC, 0xE9, 0, 0, 0, 0}).first.empty());
    // mov eax, [ebp+8] and into the end: nothing is given back
    const auto none = made({0x8B, 0x45, 0x08});
    CB_CHECK(none.first.empty() && none.second);
    // cmp dword [ebp+8], 0 / je the other / xor eax, eax / jmp over it / the other: mov eax, 1 / jmp the next place: return a ? 0 : 1;
    CB_CHECK(!made({0x83, 0x7D, 0x08, 0x00, 0x74, 0x07, 0x33, 0xC0, 0xE9, 5, 0, 0, 0, 0xB8, 1, 0, 0, 0, 0xE9, 0, 0, 0, 0}).second);
    // inc dword [ebp+8] / jmp the next place / jmp the next place: an inline function that gives nothing back, the last thing the function does
    CB_CHECK(made({0xFF, 0x45, 0x08, 0xE9, 0, 0, 0, 0, 0xE9, 0, 0, 0, 0}).second);
});

CB_TEST("analyze.conventions.unoptimised_code_shows_where_inline_functions_ended", [] {
    test::Asm a(0x401000);
    // push ebp / mov ebp, esp / push ebx, esi, edi / jmp the next place / cmp dword [ebp+8], 0 / je the second jump / inc dword [ebp+8] / jmp the next place /
    // mov eax, [ebp+8] / jmp the end / pop edi, esi, ebx / leave / ret
    for (const int b : {0x55, 0x8B, 0xEC, 0x53, 0x56, 0x57, 0xE9, 0, 0, 0, 0, 0x83, 0x7D, 0x08, 0x00, 0x74, 0x03, 0xFF, 0x45, 0x08, 0xE9, 0, 0, 0, 0, 0x8B, 0x45, 0x08, 0xE9, 0, 0, 0, 0, 0x5F, 0x5E, 0x5B, 0xC9, 0xC3}) a.raw({b});
    a.pad_to(0x401080);
    Image image = program(a, {0x401000}, 0x401080);
    image.discover();
    const auto ends = cv::inlined_ends(image.function(0x401000));
    CB_CHECK_EQ(ends.size(), std::size_t{2});   // (not the last: `return x;`)
    CB_CHECK(ends.size() == 2 && ends[0].at == 0x401006 && ends[0].from.empty());
    CB_CHECK(ends.size() == 2 && ends[1].at == 0x401014 && ends[1].from == std::vector<Va>{0x40100F});
});

// A function at 401000 as Visual C++ 4 makes it without optimisation: push ebp / mov ebp, esp / sub esp, 4 / push ebx, esi, edi / the code given (from 401009 on) / pop edi, esi, ebx / leave / ret.
static Image unoptimised(const std::vector<int>& body) {
    test::Asm a(0x401000);
    for (const int b : {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x04, 0x53, 0x56, 0x57}) a.raw({static_cast<std::uint8_t>(b)});
    for (const int b : body) a.raw({static_cast<std::uint8_t>(b)});
    for (const int b : {0x5F, 0x5E, 0x5B, 0xC9, 0xC3}) a.raw({static_cast<std::uint8_t>(b)});
    a.pad_to(0x401080);
    Image image = program(a, {0x401000}, 0x401080);
    image.discover();
    return image;
}

CB_TEST("analyze.conventions.unoptimised_code_shows_its_gotos", [] {
    const auto gotos = [](const std::vector<int>& body) {
        Image image = unoptimised(body);
        return cv::gotos(image, image.function(0x401000));
    };
    // cmp dword [ebp+8], 0 / je 401019 / jmp 401021 / jmp 40101c (nothing reaches it) / 401019: inc dword [ebp+8] / 40101c: jmp the end / 401021: jmp the end:
    // if (a) { goto done; } ++a; done:;
    const auto chosen = gotos({0x83, 0x7D, 0x08, 0x00, 0x74, 0x0A, 0xE9, 0x0D, 0, 0, 0, 0xE9, 3, 0, 0, 0, 0xFF, 0x45, 0x08, 0xE9, 5, 0, 0, 0, 0xE9, 0, 0, 0, 0});
    CB_CHECK(chosen.size() == 1 && chosen[0].at == 0x40100F && chosen[0].label == 0x40101C && chosen[0].chosen && !chosen[0].leaves && chosen[0].otherwise == 0);
    // ... with a third jump, round the `else`: if (a) { goto done; } else { ++a; } done:;
    const auto other = gotos({0x83, 0x7D, 0x08, 0x00, 0x74, 0x0F, 0xE9, 0x12, 0, 0, 0, 0xE9, 8, 0, 0, 0, 0xE9, 3, 0, 0, 0, 0xFF, 0x45, 0x08, 0xE9, 5, 0, 0, 0, 0xE9, 0, 0, 0, 0});
    CB_CHECK(other.size() == 1 && other[0].chosen && other[0].label == 0x401021 && other[0].otherwise == 0x401021);
    // inc dword [ebp+8] / jmp 40101b / jmp 401016 / 401016: jmp the end / 40101b: jmp the end: ++a; goto done; done:;
    const auto last = gotos({0xFF, 0x45, 0x08, 0xE9, 0x0A, 0, 0, 0, 0xE9, 0, 0, 0, 0, 0xE9, 5, 0, 0, 0, 0xE9, 0, 0, 0, 0});
    CB_CHECK(last.size() == 1 && last[0].at == 0x40100C && !last[0].chosen && last[0].label == 0x401016);
    // cmp dword [ebp+8], 0 / jne 401014 / jmp the end / inc dword [ebp+8] / jmp the end: if (!a) return; ++a;
    const auto leaves = gotos({0x83, 0x7D, 0x08, 0x00, 0x75, 0x05, 0xE9, 8, 0, 0, 0, 0xFF, 0x45, 0x08, 0xE9, 0, 0, 0, 0});
    CB_CHECK(leaves.size() == 1 && leaves[0].at == 0x40100F && leaves[0].chosen && leaves[0].leaves);
    // cmp dword [ebp+8], 0 / je over it / inc dword [ebp+8] / jmp the end: if (a) ++a;
    CB_CHECK(gotos({0x83, 0x7D, 0x08, 0x00, 0x74, 0x03, 0xFF, 0x45, 0x08, 0xE9, 0, 0, 0, 0}).empty());
});

CB_TEST("analyze.conventions.unoptimised_code_shows_what_it_gives_back_and_compares", [] {
    const auto in = [](const std::vector<int>& body, const auto& read) {
        Image image = unoptimised(body);
        return read(image.function(0x401000));
    };
    // mov eax, [ebp+8] / jmp the end: return a; and inc dword [ebp+8] / jmp the end
    CB_CHECK(in({0x8B, 0x45, 0x08, 0xE9, 0, 0, 0, 0}, cv::gives_something_back));
    CB_CHECK(!in({0xFF, 0x45, 0x08, 0xE9, 0, 0, 0, 0}, cv::gives_something_back));
    // mov eax, [ebp+8] / mov [ebp-4], eax / jmp the next place / mov eax, [ebp-4] / jmp the end: an inline function ended between the two
    const auto kept = in({0x8B, 0x45, 0x08, 0x89, 0x45, 0xFC, 0xE9, 0, 0, 0, 0, 0x8B, 0x45, 0xFC, 0xE9, 0, 0, 0, 0}, cv::returned_variables);
    CB_CHECK(kept.size() == 1 && kept[0].kept && kept[0].bytes == 4);
    // cmp dword [ebp+8], 0 / jbe over it / inc dword [ebp+8] / jmp the end; and with je
    CB_CHECK(in({0x83, 0x7D, 0x08, 0x00, 0x76, 0x03, 0xFF, 0x45, 0x08, 0xE9, 0, 0, 0, 0}, cv::above_zero) == std::set<Va>{0x401009, 0x40100D});
    CB_CHECK(in({0x83, 0x7D, 0x08, 0x00, 0x74, 0x03, 0xFF, 0x45, 0x08, 0xE9, 0, 0, 0, 0}, cv::above_zero).empty());
    // cmp dword [ebp+8], 0 / je the last jump / inc dword [ebp+8] / jmp the next place / jmp the end: the inline function ended in the branch, not after it
    const auto ends = in({0x83, 0x7D, 0x08, 0x00, 0x74, 0x08, 0xFF, 0x45, 0x08, 0xE9, 0, 0, 0, 0, 0xE9, 0, 0, 0, 0}, cv::inlined_ends);
    CB_CHECK(ends.size() == 1 && ends[0].at == 0x401012 && !ends[0].last);
});

CB_TEST("analyze.conventions.unoptimised_code_shows_its_variables_and_a_returned_condition", [] {
    test::Asm a(0x401000);
    // push ebp / mov ebp, esp / sub esp, 8 / push ebx, esi, edi / mov [ebp-8], ecx / call 401060 / mov [ebp-4], eax / cmp dword [ebp-4], 0 / je the xor /
    // mov eax, 5 / jmp the last jump / xor eax, eax / jmp the end / pop edi, esi, ebx / leave / ret
    for (const int b : {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x08, 0x53, 0x56, 0x57, 0x89, 0x4D, 0xF8, 0xE8, 0x4F, 0, 0, 0, 0x89, 0x45, 0xFC, 0x83, 0x7D, 0xFC, 0x00, 0x74, 0x0A,
                        0xB8, 5, 0, 0, 0, 0xE9, 2, 0, 0, 0, 0x33, 0xC0, 0xE9, 0, 0, 0, 0, 0x5F, 0x5E, 0x5B, 0xC9, 0xC3})
        a.raw({static_cast<std::uint8_t>(b)});
    a.pad_to(0x401060).raw({0xC3}).pad_to(0x401080);
    Image image = program(a, {0x401000, 0x401060}, 0x401080);
    image.discover();
    const auto stores = cv::frame_stores(image.function(0x401000));
    CB_CHECK_EQ(stores.size(), std::size_t{2});
    CB_CHECK(stores.size() == 2 && stores[0].place == -8 && stores[0].object && stores[0].at == 0x401009);
    CB_CHECK(stores.size() == 2 && stores[1].place == -4 && !stores[1].object && stores[1].since == 0x40100C && stores[1].at == 0x401011);   // (from the call on)
    CB_CHECK(cv::kept_after_calls(image.function(0x401000)) == std::set<Va>{0x401060});
    CB_CHECK(cv::held_results(image.function(0x401000)).empty());
    const auto choice = cv::returned_choice(image.function(0x401000));
    CB_CHECK(choice && choice->first == 5);
    // (measured with the compiler itself: 600 names)
    CB_CHECK(cv::frame_group("qk") == 15 && cv::frame_group("w9wj") == 7 && cv::frame_group("Vgu3Oy5Ten") == 7 && cv::frame_group("uP1NEr6L") == 8 && cv::frame_group("this") == 9);
});

CB_TEST("analyze.conventions.a_structure_of_eight_bytes_handed_on_by_value_is_loaded_before_it_is_pushed", [] {
    const auto handed = [](std::vector<int> code) {   // (after push ebp / mov ebp, esp / push ebx, esi, edi, at 401006; a function at 401060)
        test::Asm a(0x401000);
        for (const int b : {0x55, 0x8B, 0xEC, 0x53, 0x56, 0x57}) a.raw({static_cast<std::uint8_t>(b)});
        for (const int b : code) a.raw({static_cast<std::uint8_t>(b)});
        for (const int b : {0x5F, 0x5E, 0x5B, 0xC9, 0xC3}) a.raw({static_cast<std::uint8_t>(b)});
        a.pad_to(0x401060).raw({0xC3}).pad_to(0x401080);
        Image image = program(a, {0x401000, 0x401060}, 0x401080);
        image.discover();
        return cv::pairs_handed_on(image.function(0x401000));
    };
    // mov eax, [ebp+8] / mov ecx, [ebp+12] / push ecx / push eax / push 7 / call 401060
    const auto pair = handed({0x8B, 0x45, 0x08, 0x8B, 0x4D, 0x0C, 0x51, 0x50, 0x6A, 0x07, 0xE8, 0x4B, 0, 0, 0});
    CB_CHECK(pair.size() == 1 && pair[0].called == 0x401060 && pair[0].before == 1);
    CB_CHECK(pair.size() == 1 && pair[0].copied == 0);
    // mov eax, [ebp+8] / mov ecx, [ebp+12] / mov [ebp-8], eax / mov [ebp-4], ecx / mov eax, [ebp-8] / mov ecx, [ebp-4] / push ecx / push eax / call 401060: put in a variable first
    const auto copied = handed({0x8B, 0x45, 0x08, 0x8B, 0x4D, 0x0C, 0x89, 0x45, 0xF8, 0x89, 0x4D, 0xFC, 0x8B, 0x45, 0xF8, 0x8B, 0x4D, 0xFC, 0x51, 0x50, 0xE8, 0x41, 0, 0, 0});
    CB_CHECK(copied.size() == 1 && copied[0].called == 0x401060 && copied[0].copied == 0x40100C);
    // mov eax, [ebp+12] / push eax / mov eax, [ebp+8] / push eax / call 401060: two numbers
    CB_CHECK(handed({0x8B, 0x45, 0x0C, 0x50, 0x8B, 0x45, 0x08, 0x50, 0xE8, 0x4D, 0, 0, 0}).empty());
});

CB_TEST("analyze.conventions.what_a_function_removes_is_the_same_at_each_return", [] {
    const auto removed = [](std::vector<std::uint8_t> code) {
        test::Asm a(0x401000);
        for (const std::uint8_t b : code) a.raw({b});
        a.pad_to(0x401080);
        Image image = program(a, {0x401000}, 0x401080);
        image.discover();
        return cv::removed_on_return(image.function(0x401000));
    };
    CB_CHECK_EQ(removed({0x33, 0xC0, 0xC2, 0x08, 0x00}), std::int64_t{8});                            // xor eax, eax / ret 8
    CB_CHECK_EQ(removed({0x33, 0xC0, 0xC3}), std::int64_t{0});
    CB_CHECK_EQ(removed({0x85, 0xC0, 0x74, 0x03, 0xC2, 0x08, 0x00, 0xC2, 0x08, 0x00}), std::int64_t{8});   // two returns
    CB_CHECK_EQ(removed({0x85, 0xC0, 0x74, 0x03, 0xC2, 0x08, 0x00, 0xC2, 0x04, 0x00}), std::int64_t{0});   // (not one function's)
});

CB_TEST("analyze.conventions.what_is_pushed_after_a_call_tells_when_it_was_called", [] {
    const auto pushed = [](std::vector<std::uint8_t> code) {   // (at 401000; functions at 401040 and 401050)
        test::Asm a(0x401000);
        for (const std::uint8_t b : code) a.raw({b});
        a.pad_to(0x401040).raw({0xC3}).pad_to(0x401050).raw({0xC3}).pad_to(0x401080);
        Image image = program(a, {0x401000, 0x401040, 0x401050}, 0x401080);
        image.discover();
        return cv::pushes_after_calls(image.function(0x401000));
    };
    using Counts = std::map<Va, std::size_t>;
    // call 401040 / push 1 / push eax / call 401050 / ret: v = g(); f(v, 1)
    CB_CHECK(pushed({0xE8, 0x3B, 0, 0, 0, 0x6A, 0x01, 0x50, 0xE8, 0x43, 0, 0, 0, 0xC3}) == (Counts{{0x401040, 2}}));
    // push 1 / call 401040 / push eax / call 401050 / ret: f(g(), 1)
    CB_CHECK(pushed({0x6A, 0x01, 0xE8, 0x39, 0, 0, 0, 0x50, 0xE8, 0x43, 0, 0, 0, 0xC3}) == (Counts{{0x401040, 1}}));
    // call 401040 / test eax, eax / je (the ret) / push eax / call 401050 / ret: (not straight on)
    CB_CHECK(pushed({0xE8, 0x3B, 0, 0, 0, 0x85, 0xC0, 0x74, 0x06, 0x50, 0xE8, 0x41, 0, 0, 0, 0xC3}).empty());
});

CB_TEST("analyze.conventions.a_function_that_removes_its_own_arguments_is_stdcall", [] {
    // S: ret 8 -- the function removes its eight bytes of arguments itself
    test::Asm a(0x401000);
    a.raw({0xC2, 0x08, 0x00}).pad_to(0x401010);
    Image image = program(a, {0x401000}, 0x401010);
    image.discover();
    const cv::Fact s = cv::functions(image, call_graph::build(image)).at(0x401000);
    CB_CHECK(s.convention == "stdcall");
    CB_CHECK(s.removes == 8);
    CB_CHECK(s.args == 2);
    CB_CHECK(s.arg_source == "return");
    CB_CHECK(s.shape == cv::Shape::Empty);
});

CB_TEST("analyze.conventions.a_register_read_before_it_is_written_is_passed_in", [] {
    // R: mov eax,ecx; ret -- reads ecx first: `this`; and one that reads ecx and edx is fastcall
    test::Asm a(0x401000);
    a.raw({0x8B, 0xC1, 0xC3}).pad_to(0x401010);                 // mov eax,ecx; ret
    a.raw({0x8B, 0xC1, 0x03, 0xC2, 0xC3}).pad_to(0x401020);     // mov eax,ecx; add eax,edx; ret
    a.raw({0x8B, 0xC3, 0xC2, 0x04, 0x00}).pad_to(0x401030);     // mov eax,ebx; ret 4
    Image image = program(a, {0x401000, 0x401010, 0x401020}, 0x401030);
    image.discover();
    const cv::Facts facts = cv::functions(image, call_graph::build(image));
    CB_CHECK(facts.at(0x401000).reg_args == std::vector<std::string>{"ecx"});
    CB_CHECK(facts.at(0x401000).convention == "thiscall");
    CB_CHECK((facts.at(0x401010).reg_args == std::vector<std::string>{"ecx", "edx"}));
    CB_CHECK(facts.at(0x401010).convention == "fastcall");
    CB_CHECK(facts.at(0x401020).reg_args == std::vector<std::string>{"ebx"});
    CB_CHECK(facts.at(0x401020).convention == "register");
});

// NOTEPAD's 404419: `mov ax, [405080]`, and on into the function behind it, which compares AX with the character in CL.
CB_TEST("analyze.conventions.a_function_that_runs_on_into_the_next_takes_what_that_one_takes", [] {
    test::Asm a(0x401000);
    a.raw({0xB8, 0x05, 0, 0, 0});                                 // 401000: mov eax, 5
    a.raw({0x03, 0xC1, 0xC2, 0x04, 0x00}).pad_to(0x401010);       // 401005: add eax, ecx / ret 4
    a.raw({0xE8, 0x0B, 0, 0, 0}).raw({0x8B, 0xC1, 0xC3}).pad_to(0x401020);   // 401010: call 401020 (which does not come back); 401015: mov eax, ecx / ret
    a.raw({0xEB, 0xFE}).pad_to(0x401030);                         // 401020: jmp $
    Image image = program(a, {0x401000, 0x401005, 0x401010, 0x401015, 0x401020}, 0x401030);
    image.discover();
    const cv::Facts facts = cv::functions(image, call_graph::build(image));
    CB_CHECK((facts.at(0x401005).reg_args == std::vector<std::string>{"eax", "ecx"}));
    CB_CHECK(facts.at(0x401000).reg_args == std::vector<std::string>{"ecx"});
    CB_CHECK(facts.at(0x401000).removes == 4);
    CB_CHECK(facts.at(0x401000).convention == "thiscall");
    CB_CHECK(facts.at(0x401010).reg_args.empty());
});

CB_TEST("analyze.conventions.a_method_that_leaves_by_a_jump_takes_its_object_all_the_same", [] {
    test::Asm a(0x401000);
    a.raw({0xC7, 0x01, 0, 0x20, 0x40, 0});                        // 401000: mov dword [ecx], 402000h
    a.raw({0xE9, 0x15, 0, 0, 0}).pad_to(0x401010);                // 401006: jmp 401020
    a.raw({0xC7, 0x01, 0, 0x20, 0x40, 0});                        // 401010: mov dword [ecx], 402000h
    a.raw({0xE9, 0x15, 0, 0, 0}).pad_to(0x401020);                // 401016: jmp 401030, which has no return
    a.raw({0x33, 0xC0, 0xC2, 0x08, 0x00}).pad_to(0x401030);       // 401020: xor eax, eax / ret 8
    a.raw({0xEB, 0xFE}).pad_to(0x401040);                         // 401030: jmp $
    Image image = program(a, {0x401000, 0x401010, 0x401020, 0x401030}, 0x401040);
    image.discover();
    const cv::Facts facts = cv::functions(image, call_graph::build(image));
    CB_CHECK(facts.at(0x401000).convention == "thiscall");
    CB_CHECK(facts.at(0x401000).removes == 8);
    CB_CHECK(!facts.at(0x401010).convention.has_value());
});

CB_TEST("analyze.conventions.assembly_that_jumps_to_a_shared_end_with_a_register_of_its_own_is_no_method", [] {
    test::Asm a(0x401000);
    a.raw({0x0A, 0xED, 0x78, 0x01, 0xC3});                        // 401000: or ch, ch / js 401005 / ret
    a.raw({0xE9, 0x16, 0, 0, 0}).pad_to(0x401010);                // 401005: jmp 401020
    a.raw({0x0A, 0xED});                                          // 401010: or ch, ch
    a.raw({0xE9, 0x09, 0, 0, 0}).pad_to(0x401020);                // 401012: jmp 401020
    a.raw({0xC7, 0x07, 0, 0, 0, 0, 0xC3}).pad_to(0x401030);       // 401020: mov dword [edi], 0 / ret
    Image image = program(a, {0x401000, 0x401010, 0x401020}, 0x401030);
    image.discover();
    const cv::Facts facts = cv::functions(image, call_graph::build(image));
    CB_CHECK(facts.at(0x401010).convention != "thiscall");
});

CB_TEST("analyze.conventions.a_function_without_a_frame_that_takes_the_address_after_its_last_argument_is_variadic", [] {
    // sprintf: sub esp, 20h; lea ecx, [esp+2Ch]; push ecx; mov edx, [esp+2Ch]; push edx; mov eax, [esp+2Ch]; push eax; call; add esp, 2Ch; ret
    test::Asm a(0x401000);
    a.raw({0x83, 0xEC, 0x20, 0x8D, 0x4C, 0x24, 0x2C, 0x51, 0x8B, 0x54, 0x24, 0x2C, 0x52, 0x8B, 0x44, 0x24, 0x2C, 0x50});
    a.raw({0xE8, 0x29, 0x00, 0x00, 0x00, 0x83, 0xC4, 0x2C, 0xC3}).pad_to(0x401020);
    // ... and one that passes its three on: mov eax, [esp+0Ch]; push eax; mov eax, [esp+0Ch]; push eax; mov eax, [esp+0Ch]; push eax; call; add esp, 0Ch; ret
    a.raw({0x8B, 0x44, 0x24, 0x0C, 0x50, 0x8B, 0x44, 0x24, 0x0C, 0x50, 0x8B, 0x44, 0x24, 0x0C, 0x50});
    a.raw({0xE8, 0x0C, 0x00, 0x00, 0x00, 0x83, 0xC4, 0x0C, 0xC3}).pad_to(0x401040);
    a.raw({0x8B, 0x44, 0x24, 0x04, 0xC3}).pad_to(0x401050);
    Image image = program(a, {0x401000, 0x401020, 0x401040}, 0x401050);
    image.discover();
    const cv::Facts facts = cv::functions(image, call_graph::build(image));
    CB_CHECK(facts.at(0x401000).variadic);
    CB_CHECK_EQ(facts.at(0x401000).args.value_or(-1), 2);
    CB_CHECK(!facts.at(0x401020).variadic);
});

CB_TEST("analyze.conventions.an_argument_read_before_the_frame_is_there", [] {
    // T: push ebp; mov edx, [esp+8]; mov ebp, esp; mov eax, [ebp+18h]; add eax, [edx]; pop ebp; ret -- five arguments, the first read by ESP
    test::Asm a(0x401000);
    a.raw({0x55, 0x8B, 0x54, 0x24, 0x08, 0x8B, 0xEC, 0x8B, 0x45, 0x18, 0x03, 0x02, 0x5D, 0xC3}).pad_to(0x401020);
    // L: push ebp; mov ecx, [esp+0Ch]; mov ebp, esp; mov eax, ecx; pop ebp; ret -- its last argument is read nowhere else
    a.raw({0x55, 0x8B, 0x4C, 0x24, 0x0C, 0x8B, 0xEC, 0x8B, 0xC1, 0x5D, 0xC3}).pad_to(0x401040);
    // P: push ebp; mov eax, [esp+8]; mov ebp, esp; lea ecx, [ebp+0Ch]; push ecx; push eax; call L; add esp, 8; pop ebp; ret -- printf(text, ...)
    a.raw({0x55, 0x8B, 0x44, 0x24, 0x08, 0x8B, 0xEC, 0x8D, 0x4D, 0x0C, 0x51, 0x50}).call(0x401020).raw({0x83, 0xC4, 0x08, 0x5D, 0xC3}).pad_to(0x401060);
    Image image = program(a, {0x401000, 0x401020, 0x401040}, 0x401060);
    image.discover();
    const cv::Facts facts = cv::functions(image, call_graph::build(image));
    CB_CHECK(facts.at(0x401000).frame);
    CB_CHECK((facts.at(0x401000).arg_slots == std::map<std::int64_t, std::int64_t>{{0, 4}, {16, 4}}));
    CB_CHECK_EQ(facts.at(0x401000).args.value_or(-1), 5);
    CB_CHECK((facts.at(0x401020).arg_slots == std::map<std::int64_t, std::int64_t>{{4, 4}}));
    CB_CHECK(facts.at(0x401040).variadic);
    CB_CHECK_EQ(facts.at(0x401040).args.value_or(-1), 1);
});

CB_TEST("analyze.conventions.a_register_where_any_value_does_is_no_argument", [] {
    // Visual C++'s memmove, on its way backwards: neg edx; and edx, 3; mov eax, edx; ret -- and one that reads all of EDX
    test::Asm a(0x401000);
    a.raw({0xF7, 0xDA, 0x83, 0xE2, 0x03, 0x8B, 0xC2, 0xC3}).pad_to(0x401010);
    a.raw({0xF7, 0xDA, 0x83, 0xE2, 0x07, 0x8B, 0xC2, 0xC3}).pad_to(0x401020);
    a.raw({0x8B, 0xCA, 0xF7, 0xDA, 0x83, 0xE2, 0x03, 0x8B, 0xC2, 0xC3}).pad_to(0x401030);   // (it reads it elsewhere too)
    Image image = program(a, {0x401000, 0x401010, 0x401020}, 0x401030);
    image.discover();
    const cv::Facts facts = cv::functions(image, call_graph::build(image));
    CB_CHECK(facts.at(0x401000).reg_args.empty());
    CB_CHECK(facts.at(0x401000).any_value == std::vector<std::string>{"edx"});
    CB_CHECK(facts.at(0x401000).convention == "cdecl");
    CB_CHECK(facts.at(0x401010).reg_args == std::vector<std::string>{"edx"});
    CB_CHECK(facts.at(0x401010).any_value.empty());
    CB_CHECK(facts.at(0x401020).reg_args == std::vector<std::string>{"edx"});
});

CB_TEST("analyze.conventions.an_object_only_pushed_on_to_a_call_is_taken_in_ecx", [] {
    test::Asm a(0x401000);
    // WANGIMG's 40E830: mov eax, [esp + 4] / push eax / push 3 / push 11h / push ecx / call 401060 / add esp, 10h / ret 4
    a.raw({0x8B, 0x44, 0x24, 0x04, 0x50, 0x6A, 0x03, 0x6A, 0x11, 0x51, 0xE8, 0x51, 0, 0, 0, 0x83, 0xC4, 0x10, 0xC2, 0x04, 0}).pad_to(0x401020);
    // a local's room: push ecx / push 1 / call 401060 / add esp, 4 / pop ecx / ret
    a.raw({0x51, 0x6A, 0x01, 0xE8, 0x38, 0, 0, 0, 0x83, 0xC4, 0x04, 0x59, 0xC3}).pad_to(0x401030);
    // ... taken off with the argument, its address handed over: push ecx / lea eax, [esp] / push eax / call 401060 / add esp, 8 / ret
    a.raw({0x51, 0x8D, 0x04, 0x24, 0x50, 0xE8, 0x26, 0, 0, 0, 0x83, 0xC4, 0x08, 0xC3}).pad_to(0x401040);
    // a float argument's room: push ecx / fld1 / fstp dword ptr [esp] / call 401060 / add esp, 4 / ret
    a.raw({0x51, 0xD9, 0xE8, 0xD9, 0x1C, 0x24, 0xE8, 0x15, 0, 0, 0, 0x83, 0xC4, 0x04, 0xC3}).pad_to(0x401050);
    a.raw({0x51, 0xE8, 0x1A, 0, 0, 0, 0xC3}).pad_to(0x401060);   // push ecx / call 401070, which takes 4 bytes off / ret
    a.raw({0x33, 0xC0, 0xC3}).pad_to(0x401070);
    a.raw({0x8B, 0x44, 0x24, 0x04, 0xC2, 0x04, 0}).pad_to(0x401080);
    // OPENGL32's 7D2C3F03: push 1 / push [esp + 8] / push edx / push ecx / call 401060 / add esp, 10h / ret 4
    a.raw({0x6A, 0x01, 0xFF, 0x74, 0x24, 0x08, 0x52, 0x51, 0xE8, 0xD3, 0xFF, 0xFF, 0xFF, 0x83, 0xC4, 0x10, 0xC2, 0x04, 0}).pad_to(0x4010A0);
    Image image = program(a, {0x401000, 0x401020, 0x401030, 0x401040, 0x401050, 0x401060, 0x401070, 0x401080}, 0x4010A0);
    image.discover();
    const cv::Facts facts = cv::functions(image, call_graph::build(image));
    CB_CHECK(facts.at(0x401000).convention == "thiscall");
    CB_CHECK(facts.at(0x401020).convention == "cdecl");
    CB_CHECK(facts.at(0x401030).convention == "cdecl");
    CB_CHECK(facts.at(0x401040).convention == "cdecl");
    CB_CHECK(facts.at(0x401050).convention == "thiscall");
    CB_CHECK(facts.at(0x401080).convention == "fastcall");
});

// GDI32's BFF460ED: it uses ECX, and EDX only reaches the function it calls.
CB_TEST("analyze.conventions.a_second_register_handed_on_untouched_is_taken", [] {
    const auto inputs = [](std::vector<std::uint8_t> code) {
        test::Asm a(0x401000);
        for (const std::uint8_t b : code) a.raw({b});
        a.pad_to(0x401020).raw({0x8B, 0xC1, 0x03, 0xC2, 0xC3}).pad_to(0x401080);   // mov eax, ecx / add eax, edx / ret
        Image image = program(a, {0x401000, 0x401020}, 0x401080);
        image.discover();
        return cv::functions(image, call_graph::build(image)).at(0x401000).reg_args;
    };
    using Names = std::vector<std::string>;
    CB_CHECK(inputs({0x8B, 0xC1, 0x8B, 0x08, 0xE8, 0x17, 0, 0, 0, 0xC3}) == Names({"ecx", "edx"}));              // mov eax, ecx / mov ecx, [eax] / call 401020 / ret
    CB_CHECK(inputs({0x8B, 0xC1, 0x8B, 0x08, 0x33, 0xD2, 0xE8, 0x15, 0, 0, 0, 0xC3}) == Names({"ecx"}));        // (xor edx, edx before the call)
    CB_CHECK(inputs({0x33, 0xC9, 0xE8, 0x19, 0, 0, 0, 0xC3}).empty());                                          // (xor ecx, ecx: no function takes EDX alone)
});

// GDI32's BFF461B7: what a call through a register takes off is not known, but nobody saves a register between two arguments.
CB_TEST("analyze.conventions.a_register_pushed_after_a_constant_for_a_call_through_a_register_is_taken", [] {
    const auto inputs = [](std::vector<std::uint8_t> code) {
        test::Asm a(0x401000);
        a.raw({0x8B, 0x35, 0x40, 0x10, 0x40, 0x00});   // mov esi, [401040h]
        for (const std::uint8_t b : code) a.raw({b});
        a.pad_to(0x401020).ret().pad_to(0x401080);
        Image image = program(a, {0x401000, 0x401020}, 0x401080);
        image.discover();
        return cv::functions(image, call_graph::build(image)).at(0x401000).reg_args;
    };
    CB_CHECK(inputs({0x6A, 0x2A, 0x51, 0x50, 0xFF, 0xD6, 0xC3}) == std::vector<std::string>{"ecx"});   // push 2Ah / push ecx / push eax / call esi / ret
    CB_CHECK(inputs({0x51, 0x50, 0xFF, 0xD6, 0xC3}).empty());                                          // (no argument before it: it can be saved)
    CB_CHECK(inputs({0x6A, 0x2A, 0x51, 0x50, 0xFF, 0xD6, 0x59, 0xC3}).empty());                        // (pop ecx after the call)
});

// GDI32's BFF497EB gives its callers a value on most ways out and what they had in EAX on another; BFF495C6 ends with a call of it.
CB_TEST("analyze.conventions.functions_that_leave_eax_as_it_was_give_nothing", [] {
    const auto nothing = [](bool reads, const std::set<Va>& kept) {
        test::Asm a(0x401000);
        a.call(0x401020).call(0x401040).call(0x401060);
        if (reads) a.raw({0x85, 0xC0}).call(0x401040).raw({0x85, 0xC0});                            // test eax, eax / call 401040 / test eax, eax
        a.raw({0x33, 0xC0, 0xC3}).pad_to(0x401020);                                                // xor eax, eax / ret
        a.raw({0x83, 0x7C, 0x24, 0x04, 0, 0x74, 0x05, 0xB8, 1, 0, 0, 0, 0xC3}).pad_to(0x401040);   // cmp [esp + 4], 0 / je the ret / mov eax, 1 / ret
        a.call(0x401020).raw({0x5A, 0xC3}).pad_to(0x401060);                                       // call 401020 / pop edx / ret
        a.raw({0xB8, 1, 0, 0, 0, 0xC3}).pad_to(0x401080);                                          // mov eax, 1 / ret
        Image image = program(a, {0x401000, 0x401020, 0x401040, 0x401060}, 0x401080);
        image.discover();
        return cv::give_nothing(image, cv::functions(image, call_graph::build(image)), kept);
    };
    CB_CHECK(nothing(false, {}) == (std::set<Va>{0x401020, 0x401040}));
    CB_CHECK(nothing(false, {0x401020}) == (std::set<Va>{0x401040}));   // its result is somebody's; what the one that gives it on leaves, nobody reads
    CB_CHECK(nothing(false, {0x401040}).empty());    // that of the one that gives it on is somebody's, and so this one's
    CB_CHECK(nothing(true, {}).empty());             // a caller reads what the last call left, through the function that ends with it
});

// COMCTL32's BFEF3C61 uses its argument through EAX and returns with it, or calls something; BFED90F7 ends in a call on both ways. Nobody reads what they leave.
CB_TEST("analyze.conventions.functions_whose_code_shows_no_result_give_nothing", [] {
    const auto nothing = [](std::initializer_list<int> body, std::initializer_list<int> behind = {}) {
        test::Asm a(0x401000);
        a.raw({0x6A, 0}).call(0x401020).raw(behind).raw({0x33, 0xC0, 0xC3}).pad_to(0x401020);   // push 0 / call 401020 / `behind` / xor eax, eax / ret
        a.raw({0x8B, 0x44, 0x24, 0x04}).raw(body).raw({0xC2, 0x04, 0}).pad_to(0x401040);        // mov eax, [esp + 4] / `body` / ret 4
        a.raw({0xB8, 1, 0, 0, 0, 0xC3}).pad_to(0x401060);                                       // mov eax, 1 / ret
        Image image = program(a, {0x401000, 0x401020, 0x401040}, 0x401060);
        image.discover();
        return cv::give_nothing(image, cv::functions(image, call_graph::build(image)), {}).contains(0x401020);
    };
    const std::initializer_list<int> uses = {0xF6, 0x40, 0x2C, 0x02, 0x75, 0x05, 0xE8, 0x11, 0, 0, 0};   // test byte [eax + 2Ch], 2 / jne the ret / call 401040
    CB_CHECK(nothing(uses));
    CB_CHECK(nothing({0xE8, 0x17, 0, 0, 0}));            // call 401040: what that left
    CB_CHECK(!nothing(uses, {0x85, 0xC0}));              // test eax, eax behind the call of it
    CB_CHECK(!nothing({}));                              // the value is loaded to be given back
    CB_CHECK(!nothing({0x85, 0xC0, 0x75, 0x05, 0xB8, 5, 0, 0, 0}));   // test eax, eax / jne the ret / mov eax, 5
    CB_CHECK(!nothing({0x40}));                          // inc eax
    CB_CHECK(!nothing({0x8B, 0xC1, 0xC7, 0x00, 0, 0x30, 0x40, 0}));   // mov eax, ecx / mov dword [eax], 403000h: a constructor
});

// KERNEL32's BFF7426D leaves a critical section; its callers have their results in EAX as they call it.
CB_TEST("analyze.conventions.a_function_that_puts_eax_away_and_takes_it_back_keeps_it", [] {
    const auto keeps = [](std::initializer_list<int> body) {
        test::Asm a(0x401000);
        a.raw({0x8B, 0x54, 0x24, 0x04}).raw(body).pad_to(0x401020);   // mov edx, [esp + 4] / `body`
        a.raw({0xFF, 0x0A, 0xC3}).pad_to(0x401040);                   // dec [edx] / ret
        Image image = program(a, {0x401000, 0x401020}, 0x401040);
        image.discover();
        return cv::keep_eax(image, cv::functions(image, call_graph::build(image))).contains(0x401000);
    };
    CB_CHECK(keeps({0x50, 0xE8, 0x16, 0, 0, 0, 0x58, 0xC2, 0x04, 0}));               // push eax / call 401020 / pop eax / ret 4
    CB_CHECK(!keeps({0x50, 0x52, 0xE8, 0x15, 0, 0, 0, 0x58, 0x59, 0xC2, 0x04, 0}));   // push eax / push edx / call / pop eax / pop ecx / ret 4
    CB_CHECK(!keeps({0x31, 0xC0, 0x50, 0xE8, 0x14, 0, 0, 0, 0x58, 0xC2, 0x04, 0}));   // xor eax, eax first
    CB_CHECK(!keeps({0x50, 0xE8, 0x16, 0, 0, 0, 0x59, 0xC2, 0x04, 0}));               // pop ecx
});

// KERNEL32's BFF76994 adds two numbers of 64 bits; who calls it reads the upper half in EDX.
CB_TEST("analyze.conventions.a_result_whose_upper_half_is_read_is_one_of_64_bits", [] {
    const auto wide = [](std::initializer_list<int> reads, std::initializer_list<int> sets) {
        test::Asm a(0x401000);
        a.call(0x401040).raw(reads).raw({0xC3}).pad_to(0x401020);
        a.raw({0x8B, 0x44, 0x24, 0x04}).raw(sets).raw({0xC2, 0x08, 0}).pad_to(0x401040);   // mov eax, [esp + 4] / `sets` / ret 8
        a.raw({0x6A, 0, 0x6A, 1}).call(0x401020).raw({0xC3}).pad_to(0x401060);             // push 0 / push 1 / call 401020 / ret
        Image image = program(a, {0x401000, 0x401020, 0x401040}, 0x401060);
        image.discover();
        return cv::wide_results(image, cv::functions(image, call_graph::build(image)));
    };
    const std::initializer_list<int> store = {0x89, 0x15, 0, 0x30, 0x40, 0}, sets = {0x8B, 0x54, 0x24, 0x08};   // mov [403000h], edx;  mov edx, [esp + 8]
    CB_CHECK(wide(store, sets) == (std::set<Va>{0x401020, 0x401040}));
    CB_CHECK(wide({0xBA, 1, 0, 0, 0, 0x89, 0x15, 0, 0x30, 0x40, 0}, sets).empty());   // mov edx, 1 first
    CB_CHECK(wide(store, {0x90}).empty());                                            // the function leaves EDX alone
});

// Calculator of Windows NT 4 has fmod in itself: `mov edx, table / jmp`, and the table begins with the name.
CB_TEST("analyze.conventions.the_librarys_mathematics_in_a_program_is_known_by_its_table", [] {
    test::Asm a(0x401000);
    a.raw({0xBA}).dword(0x401080).jmp(0x401040).pad_to(0x401010);                                                // fmod
    a.raw({0xBA}).dword(0x401080).raw({0xEB, 0x01, 0xCC}).jmp(0x401060).pad_to(0x401020);                        // _CIfmod, by way of another jump
    a.raw({0xBA}).dword(0x401090).jmp(0x401040).pad_to(0x401040);                                                // a table with no name
    a.raw({0x55, 0x8B, 0xEC, 0x81, 0xC4, 0x60, 0xFD, 0xFF, 0xFF, 0x53, 0xFF, 0x75, 0x0C, 0xC3}).pad_to(0x401060);   // push [ebp + 0Ch]
    a.raw({0x55, 0x8B, 0xEC, 0x81, 0xC4, 0x60, 0xFD, 0xFF, 0xFF, 0x53, 0x9B, 0xD9, 0xBD, 0xC3}).pad_to(0x401080);   // fstcw
    a.raw({4, 'f', 'm', 'o', 'd', 0, 0, 0, 0, 0, 0, 0, 0, 2}).pad_to(0x401090, 0);
    a.raw({4, 'f', 'm', 'o', 'd', 1, 0, 0, 0, 0, 0, 0, 0, 2}).pad_to(0x4010A0, 0);
    const auto read = [&](Va at, std::int64_t n) {
        const auto& all = a.bytes();
        const std::size_t from = static_cast<std::size_t>(at - 0x401000);
        return from >= all.size() ? cb::Bytes() : cb::Bytes(all.begin() + static_cast<std::ptrdiff_t>(from), all.begin() + static_cast<std::ptrdiff_t>(std::min(all.size(), from + static_cast<std::size_t>(n))));
    };
    CB_CHECK(cv::mathematics_of(read, 0x401000) == "fmod");
    CB_CHECK(cv::mathematics_of(read, 0x401010) == "_CIfmod");
    CB_CHECK(!cv::mathematics_of(read, 0x401020) && !cv::mathematics_of(read, 0x401040));
});

// Performance Monitor's eGetTimeInterval: two ways to one end, a number on the coprocessor's stack on both.
CB_TEST("analyze.conventions.a_number_left_on_the_coprocessors_stack_on_every_path_is_the_result", [] {
    test::Asm a(0x401000);
    a.raw({0x55, 0x8B, 0xEC, 0x8B, 0x45, 0x08, 0x85, 0xC0, 0x75, 0x04});                         // push ebp / mov ebp, esp / mov eax, [ebp + 8] / test eax, eax / jne the other
    a.raw({0xD9, 0xEE, 0xEB, 0x05, 0xD9, 0xE8, 0x8B, 0x45, 0x08, 0x8B, 0xE5, 0x5D, 0xC3}).pad_to(0x401020);   // fldz / jmp end; fld1 / mov eax, [ebp + 8]; end: mov esp, ebp / pop ebp / ret
    a.raw({0x6A, 0x01}).call(0x401000).raw({0x83, 0xC4, 0x04, 0xD8, 0xC0, 0x85, 0xC0, 0x74, 0x00, 0x90, 0xC3}).pad_to(0x401040);   // a call of it / fadd st0 / test / je next / nop / ret
    a.raw({0x6A, 0x01}).call(0x401000).raw({0x83, 0xC4, 0x04, 0xDD, 0xD8, 0x33, 0xC0, 0xC3}).pad_to(0x401060);                   // a call of it / fstp st0 / xor eax, eax / ret
    a.raw({0x85, 0xC9, 0x74, 0x02, 0xD9, 0xE8, 0x8B, 0xC1, 0xC3}).pad_to(0x401080);                                               // test ecx, ecx / je end / fld1; end: mov eax, ecx / ret: one path leaves none
    a.raw({0xD9, 0xE8}).call(0x4010A0).raw({0x8B, 0xC8, 0xC3}).pad_to(0x4010A0);                                                  // fld1 / a call of the next / mov ecx, eax / ret
    a.raw({0x83, 0xEC, 0x08, 0xDF, 0x3C, 0x24, 0x58, 0x5A, 0xC3}).pad_to(0x4010C0);                                               // sub esp, 8 / fistp qword [esp] / pop eax / pop edx / ret: _ftol, without its name
    Image image = program(a, {0x401000, 0x401020, 0x401040, 0x401060, 0x401080, 0x4010A0}, 0x4010C0);
    image.discover();
    const cv::Facts facts = cv::functions(image, call_graph::build(image));
    CB_CHECK(facts.at(0x401000).result == cv::ResultKind::Float);
    CB_CHECK(facts.at(0x401020).result == cv::ResultKind::Float);
    CB_CHECK(facts.at(0x401040).result != cv::ResultKind::Float);
    CB_CHECK(facts.at(0x401060).result == cv::ResultKind::Float);
    CB_CHECK(facts.at(0x401080).result != cv::ResultKind::Float);
    CB_CHECK(facts.at(0x4010A0).result != cv::ResultKind::Float);
    CB_CHECK(cv::float_library("floor") == "8f\t8f" && cv::float_library("pow") == "8f\t8f,8f" && !cv::float_library("floorf") && !cv::float_library("strtol"));
});

CB_TEST("analyze.conventions.the_systems_functions_of_64_bits_are_known_by_name", [] {
    for (const char* name : {"RtlExtendedLargeIntegerDivide", "KeQueryPerformanceCounter", "MmGetPhysicalAddress", "ExInterlockedAddLargeInteger", "_atoi64", "ldiv"}) CB_CHECK(cv::gives_eight_bytes(name));
    for (const char* name : {"RtlLargeIntegerToChar", "QueryPerformanceCounter", "RtlEnlargedUnsignedDivide", "", "lstrlenA"}) CB_CHECK(!cv::gives_eight_bytes(name));
    // a function with such a name, and one that hands on what it left to a caller that reads EDX
    test::Asm a(0x401000);
    a.call(0x401040).raw({0x89, 0x15, 0, 0x30, 0x40, 0, 0xC3}).pad_to(0x401020);   // call 401040 / mov [403000h], edx / ret
    a.raw({0x0F, 0x31, 0xC2, 0x08, 0}).pad_to(0x401040);                           // rdtsc / ret 8
    a.raw({0x6A, 0, 0x6A, 1}).call(0x401020).raw({0xC3}).pad_to(0x401060);
    Image image = program(a, {0x401000, 0x401020, 0x401040}, 0x401060);
    image.discover();
    cv::Facts facts = cv::functions(image, call_graph::build(image));
    facts.at(0x401020).name = "RtlLargeIntegerNegate";
    CB_CHECK(cv::wide_results(image, facts) == (std::set<Va>{0x401020, 0x401040}));
});

CB_TEST("analyze.conventions.a_compare_of_a_fixed_number_of_bytes_takes_no_flag_from_the_caller", [] {
    test::Asm a(0x401000);
    a.raw({0xB9, 0x10, 0, 0, 0, 0xF3, 0xA6, 0x0F, 0x94, 0xC0, 0xC3}).pad_to(0x401010);   // mov ecx, 10h / repe cmpsb / sete al / ret
    a.raw({0x8B, 0xCA, 0xF3, 0xA6, 0x0F, 0x94, 0xC0, 0xC3}).pad_to(0x401020);            // mov ecx, edx: it may be 0
    a.raw({0x0F, 0x94, 0xC0, 0xB9, 0x10, 0, 0, 0, 0xF3, 0xA6, 0xC3}).pad_to(0x401030);   // sete al first
    Image image = program(a, {0x401000, 0x401010, 0x401020}, 0x401030);
    image.discover();
    const cv::Facts facts = cv::functions(image, call_graph::build(image));
    CB_CHECK(facts.at(0x401000).any_value == std::vector<std::string>{"zf"});
    CB_CHECK(facts.at(0x401010).any_value.empty());
    CB_CHECK(facts.at(0x401020).any_value.empty());
});

CB_TEST("analyze.conventions.names_are_the_functions_or_their_address", [] {
    test::Sample sample;
    ImageSpec spec = sample.spec();
    spec.function_names[sample.B] = "the_zero";
    Image image(std::move(spec));
    image.discover();
    const cv::Facts facts = cv::functions(image, call_graph::build(image));
    CB_CHECK_EQ(facts.at(sample.B).name, std::string("the_zero"));
    CB_CHECK_EQ(facts.at(sample.A).name, std::string("401000"));
    // D tail-calls B, which has a name now
    CB_CHECK(facts.at(sample.D).tail_calls == std::vector<std::string>{"the_zero"});
});

CB_TEST("analyze.conventions.the_document_has_the_keys_the_analysis_has_always_written", [] {
    Analysed a;
    // B: every key a function has, `constant` because it returns one; no tail_calls, loops, string_ops, float, variadic, entry or procedure
    CB_CHECK_EQ(document(a.at(a.sample.B)),
                std::string("{\"addr\": 4198432, \"arg_source\": \"callers\", \"args\": 2, \"constant\": 0, \"convention\": \"cdecl\", "
                            "\"frame\": false, \"kind\": \"convention\", \"locals\": 0, \"name\": \"401020\", \"reg_args\": [], \"removes\": 0, "
                            "\"result\": \"flag\", \"result_evidence\": {\"callers_ignore\": 0, \"callers_use\": 0}, \"saved\": [], "
                            "\"shape\": \"constant\"}"));
    // D: a tail call, and nulls for what it does not say
    CB_CHECK_EQ(document(a.at(a.sample.D)),
                std::string("{\"addr\": 4198496, \"arg_source\": null, \"args\": null, \"convention\": null, \"frame\": false, "
                            "\"kind\": \"convention\", \"locals\": 0, \"name\": \"401060\", \"reg_args\": [], \"removes\": null, "
                            "\"result\": null, \"result_evidence\": {\"callers_ignore\": 0, \"callers_use\": 0}, \"saved\": [], "
                            "\"shape\": \"calls\", \"tail_calls\": [\"401020\"]}"));
});

CB_TEST("analyze.conventions.what_is_not_code_has_a_short_document", [] {
    cv::Fact f;
    f.addr = 0x401000;
    f.name = "401000";
    f.shape = cv::Shape::NotCode;
    CB_CHECK_EQ(document(f), std::string("{\"addr\": 4198400, \"arg_source\": null, \"args\": null, \"convention\": null, \"kind\": "
                                         "\"convention\", \"name\": \"401000\", \"shape\": \"not code\"}"));
});

// FTSRCH of Windows NT 4: a `__finally` inside the function ends in a `ret` of its own, which is not the function's.
CB_TEST("analyze.conventions.the_return_of_a_handler_removes_nothing_of_the_functions", [] {
    const auto removes = [](bool frame) {
        test::Asm a(0x401000);
        if (frame) a.raw({0x64, 0xA1, 0x00, 0x00, 0x00, 0x00, 0x50});   // mov eax, fs:[0] / push eax
        else a.raw({0xA1, 0x00, 0x20, 0x40, 0x00, 0x50});               // mov eax, [402000h] / push eax
        a.raw({0x85, 0xC0, 0x74, 0x03, 0x33, 0xC0, 0xC3});              // test eax, eax / jz over it / xor eax, eax / ret
        a.raw({0x58, 0x8B, 0x44, 0x24, 0x04, 0xC2, 0x04, 0x00});        // pop eax / mov eax, [esp+4] / ret 4
        a.pad_to(0x401020);
        Image image = program(a, {0x401000}, 0x401020);
        image.discover();
        return cv::functions(image, call_graph::build(image)).at(0x401000).removes;
    };
    CB_CHECK(removes(true) == 4);
    CB_CHECK(removes(false) == 0);   // (the smaller of two)
});

CB_TEST("analyze.conventions.the_summary_is_what_dispatch_and_structures_read", [] {
    Analysed a;
    const ConventionFacts summary = cv::summary(a.facts);
    CB_CHECK_EQ(summary.size(), a.facts.size());
    CB_CHECK_EQ(summary.at(a.sample.B).convention, std::string("cdecl"));
    CB_CHECK(summary.at(a.sample.B).removes == 0);
    CB_CHECK(summary.at(a.sample.A).frame);
    CB_CHECK_EQ(summary.at(a.sample.D).convention, std::string());   // no return seen: no convention
    CB_CHECK(!summary.at(a.sample.D).removes.has_value());
});

CB_TEST("analyze.conventions.duplicates_are_functions_with_the_same_code", [] {
    Analysed a;
    // I and J push different strings: not the same code. Nothing in the sample repeats.
    CB_CHECK(cv::duplicates(a.image).empty());
    CB_CHECK(cv::duplicates(a.image, 1).empty());
    // the signature is a SHA-1, equal for the same code and different for another
    CB_CHECK_EQ(cv::signature(a.image, a.image.function(a.sample.B)).size(), std::size_t{40});
    CB_CHECK(cv::signature(a.image, a.image.function(a.sample.B)) != cv::signature(a.image, a.image.function(a.sample.H)));
    // two copies of `xor eax,eax; inc eax; inc eax; ret` and a shorter function
    ImageSpec spec;
    spec.kind = ImageKind::Pe;
    spec.bits = 32;
    spec.flat = true;
    Span code;
    code.va = 0x401000;
    code.data = {0x33, 0xC0, 0x40, 0x40, 0xC3, 0xCC, 0xCC, 0xCC, 0x33, 0xC0, 0x40, 0x40, 0xC3, 0xCC, 0xCC, 0xCC, 0x33, 0xC0, 0xC3, 0xCC};
    code.executable = true;
    code.initialised = static_cast<Va>(code.data.size());
    spec.spans = {code};
    spec.functions = {{0x401000, 0x401008}, {0x401008, 0x401010}, {0x401010, 0x401014}};
    spec.roots = {0x401000};
    Image image(std::move(spec));
    const auto groups = cv::duplicates(image, 3);
    CB_CHECK_EQ(groups.size(), std::size_t{1});
    CB_CHECK((groups[0] == std::vector<Va>{0x401000, 0x401008}));   // (the function of two instructions is below the least)
    CB_CHECK(cv::duplicates(image, 5).empty());                     // (the copies have four)
});

CB_TEST("analyze.conventions.the_bridge_layer_is_the_thunk_apis_a_module_imports", [] {
    test::Sample sample;
    Image plain(sample.spec());
    CB_CHECK(cv::thunk_layer(plain).empty());
    ImageSpec bridge = sample.spec();
    bridge.imports = {{sample.exit_slot, "KERNEL32!QT_Thunk"}, {sample.wsprintf_slot, "KERNEL32!ThunkConnect32"}, {sample.buffer, "USER32!wsprintfA"}};
    Image layer(std::move(bridge));
    const auto apis = cv::thunk_layer(layer);
    CB_CHECK((apis == std::vector<std::string>{"QT_THUNK", "THUNKCONNECT32"}));   // upper case, sorted; wsprintfA is not one
});

// ---- the report ------------------------------------------------------------------------------------------------------------------

CB_TEST("analyze.conventions.the_report_counts_and_describes", [] {
    Analysed a;
    const cv::Report r = cv::analyse(a.image, a.graph);
    CB_CHECK_EQ(r.counts.functions, std::int64_t{10});
    CB_CHECK_EQ(r.counts.convention_known, std::int64_t{9});          // all but D
    CB_CHECK_EQ(r.counts.caller_removes_arguments, std::int64_t{9});  // every return is a plain `ret`
    CB_CHECK_EQ(r.counts.callee_removes_arguments, std::int64_t{0});
    CB_CHECK_EQ(r.counts.argument_count_known, std::int64_t{3});      // B and H from their callers, C from its frame
    CB_CHECK_EQ(r.counts.argument_count_from_callers, std::int64_t{2});
    CB_CHECK_EQ(r.counts.argument_count_from_frame, std::int64_t{1});
    CB_CHECK_EQ(r.counts.result_known, std::int64_t{7});
    CB_CHECK_EQ(r.counts.empty_or_constant, std::int64_t{2});         // B and H
    CB_CHECK_EQ(r.counts.leaf, std::int64_t{2});
    CB_CHECK_EQ(r.counts.tail_calling, std::int64_t{1});
    CB_CHECK_EQ(r.counts.duplicate_groups, std::int64_t{0});
    CB_CHECK_EQ(r.text.size(), std::size_t{1});
    CB_CHECK_EQ(r.text[0], std::string("conventions: cdecl 9, unknown 1"));
});

CB_TEST("analyze.conventions.the_fact_table_rows", [] {
    Analysed a;
    const cv::Report r = cv::analyse(a.image, a.graph);
    const std::vector<facts::Row> rows = cv::fact_rows(r, ImageKind::Pe);
    CB_CHECK_EQ(rows.size(), std::size_t{10});   // one per function: no duplicates, no bridge
    CB_CHECK_EQ(rows[0].addr, std::string("401000"));
    CB_CHECK_EQ(rows[0].kind, std::string("convention"));
    CB_CHECK(facts::to_text(rows[1].value).find("\"name\": \"401020\"") != std::string::npos);
    // the report of a module with a bridge: a `thunk_layer` row with no address
    ImageSpec bridge = a.sample.spec();
    bridge.imports = {{a.sample.exit_slot, "KERNEL32!FT_Thunk"}};
    Image layer(std::move(bridge));
    layer.discover();
    const cv::Report b = cv::analyse(layer, call_graph::build(layer));
    const auto bridge_rows = cv::fact_rows(b, ImageKind::Pe);
    CB_CHECK_EQ(bridge_rows.back().kind, std::string("thunk_layer"));
    CB_CHECK_EQ(bridge_rows.back().addr, std::string());
    CB_CHECK_EQ(facts::to_text(bridge_rows.back().value), std::string("{\"addr\": null, \"imports\": [\"FT_THUNK\"], \"kind\": \"thunk_layer\"}"));
    CB_CHECK_EQ(b.text.back(), std::string("16/32-bit bridge imports: FT_THUNK"));
});

// ---- fifteen real modules ----------------------------------------------------------------------------------------------------------

namespace {

std::string counts_text(const cv::Counts& c) {
    return std::format("{} {} {} {} {} {} {} {} {} {} {} {} {} {} {} {} {} {} {} {} {} {} {} {} {}", c.functions, c.convention_known,
                       c.callee_removes_arguments, c.caller_removes_arguments, c.argument_count_known, c.argument_count_from_return,
                       c.argument_count_from_callers, c.argument_count_from_frame, c.register_arguments, c.this_in_ecx, c.result_known,
                       c.result_none, c.import_thunks, c.jump_thunks, c.tail_calling, c.empty_or_constant, c.leaf, c.with_loops,
                       c.inline_string_operations, c.floating_point, c.variadic, c.system_called_procedures, c.duplicate_groups,
                       c.duplicate_functions, c.bridge_imports);
}

// The counts reported, in the order of cv::Counts.
constexpr const char* kCountKeys[] = {"functions", "convention_known", "callee_removes_arguments", "caller_removes_arguments", "argument_count_known",
                          "argument_count_from_return", "argument_count_from_callers", "argument_count_from_frame", "register_arguments",
                          "this_in_ecx", "result_known", "result_none", "import_thunks", "jump_thunks", "tail_calling", "empty_or_constant",
                          "leaf", "with_loops", "inline_string_operations", "floating_point", "variadic", "system_called_procedures",
                          "duplicate_groups", "duplicate_functions", "bridge_imports"};

std::string counts_text(const Json& j) {
    std::string out;
    for (const char* k : kCountKeys) out += (out.empty() ? "" : " ") + std::to_string(j.at(k).get<std::int64_t>());
    return out;
}

}  // namespace

CB_TEST("analyze.conventions.golden_the_facts_of_fifteen_real_modules", [] {
    std::size_t functions = 0, procedures = 0, with_registers = 0, thiscalls = 0, entries = 0;
    for (const char* m : cb::analyze::test::kGoldenModules) {
        const std::string module = m;
        const std::filesystem::path golden = cb::testing::data_path("analyze/testdata/" + module + ".conventions.json");
        Json want = cb::json::load(golden);
        Image image(cb::analyze::test::read_golden_image(module));
        image.discover();
        const call_graph::Graph graph = call_graph::build(image);
        const cv::Report report = cv::analyse(image, graph);
        if (cb::testing::regold_requested()) {   // (CB_REGOLD: the file is written from what the analysis says now; read the diff)
            Json digests = Json::array();
            for (const auto& [at, fact] : report.facts) digests.push_back(Json::array({at, cb::crypto::crc32(cb::as_bytes(document(fact)))}));
            want["digests"] = digests;
            std::istringstream numbers(counts_text(report.counts));
            for (const char* k : kCountKeys) {
                std::int64_t n = 0;
                numbers >> n;
                want["counts"][k] = n;
            }
            want["text"] = report.text;
            for (Json& whole : want["full"])
                if (const auto it = report.facts.find(whole.at("addr").get<std::int64_t>()); it != report.facts.end())
                    whole = cb::json::parse(document(it->second));
            cb::json::save(golden, want, cb::json::Style::PythonCompatible);
        }
        const Json& digests = want.at("digests");
        expect(report.facts.size() == digests.size(), std::format("{}: {} facts, wanted {}", module, report.facts.size(), digests.size()));
        for (const Json& row : digests) {
            const Va at = row.at(0).get<std::int64_t>();
            const auto it = report.facts.find(at);
            if (it == report.facts.end()) {
                expect(false, std::format("{}: no fact for {:x}", module, at));
                continue;
            }
            const std::string text = document(it->second);
            const auto crc = cb::crypto::crc32(cb::as_bytes(text));
            expect(crc == row.at(1).get<std::uint32_t>(), std::format("{}: the fact of {:x} differs: {}", module, at, text));
            ++functions;
            procedures += it->second.procedure.has_value();
            with_registers += !it->second.reg_args.empty();
            thiscalls += it->second.convention == "thiscall";
            entries += !it->second.entry.empty();
        }
        expect(counts_text(report.counts) == counts_text(want.at("counts")),
               std::format("{}: counts {} wanted {}", module, counts_text(report.counts), counts_text(want.at("counts"))));
        std::vector<std::string> text(want.at("text").size());
        for (std::size_t i = 0; i < text.size(); ++i) text[i] = want.at("text").at(i).get<std::string>();
        expect(report.text == text, std::format("{}: report lines differ", module));
        // the rows that are not a function's: the groups of identical functions and the bridge layer
        const std::vector<facts::Row> rows = cv::fact_rows(report, image.kind());
        std::vector<const facts::Row*> other;
        for (const facts::Row& r : rows)
            if (r.kind != "convention") other.push_back(&r);
        expect(other.size() == want.at("rows").size(), std::format("{}: {} other rows, wanted {}", module, other.size(), want.at("rows").size()));
        for (std::size_t k = 0; k < other.size() && k < want.at("rows").size(); ++k) {
            const Json& w = want.at("rows").at(k);
            expect(w.at("kind").get<std::string>() == other[k]->kind, std::format("{}: row kind", module));
            if (other[k]->kind == "duplicates") {
                expect(w.at("addr").get<std::int64_t>() == other[k]->value.get("addr")->integer().value(), std::format("{}: duplicates addr", module));
                std::vector<std::string> names, got;
                for (const auto& n : w.at("functions")) names.push_back(n.get<std::string>());
                for (const auto& n : *other[k]->value.get("functions")->list()) got.push_back(*n.text());
                expect(names == got, std::format("{}: duplicates functions", module));
            }
        }
        // the documents the file keeps whole
        for (const Json& whole : want.at("full")) {
            const Va at = whole.at("addr").get<std::int64_t>();
            const auto it = report.facts.find(at);
            expect(it != report.facts.end() && document(it->second) == cb::json::dump(whole, cb::json::Style::PythonCompatible),
                   std::format("{}: the whole fact of {:x} differs", module, at));
        }
    }
    // what the modules between them exercise: the less common facts are in the comparison
    CB_CHECK(functions > 900);
    CB_CHECK(procedures > 0);
    CB_CHECK(with_registers > 0);
    CB_CHECK(thiscalls > 0);
    CB_CHECK(entries > 0);
});
