// Tests of verify/lanes/win64: the inputs, an x64 image as the lane runs it, one run's fingerprint in Unicorn's x64, and verdicts on a
// rebuilt function placed beside the original. The original is formats/xboxone_test_image's PE32+ (its entry calls Sleep(100) through
// the import table and returns the 7 it keeps; `add` returns RCX + RDX); the "rebuilt" code is a few bytes put at the lane's base.
#include "verify/lanes/win64.hpp"

#include <algorithm>
#include <format>
#include <set>
#include <span>

#include "core/fs.hpp"
#include "core/sys.hpp"
#include "core/testing.hpp"
#include "formats/xboxone_test_image.hpp"

namespace cb::verify::lanes {
namespace {

using Lane = Win64Lane;
namespace xt = formats::xboxone_test;
constexpr std::uint64_t kRebuilt = 0x150000000;

// The test image written out and read as the lane reads it.
Lane::Image test_image() {
    const fs::ScopedTempDir dir("cbw64");
    const std::filesystem::path file = dir.path() / "test.exe";
    fs::write_file(file, xt::pe(false));
    return Lane::read_image(file);
}

// A context with the test image, and `code` as the rebuilt side at kRebuilt.
Lane::Context context_with(Bytes code) {
    Lane::Context c;
    c.original = test_image();
    Lane::Image rebuilt;
    rebuilt.base = kRebuilt;
    rebuilt.end = kRebuilt + 0x1000;
    rebuilt.regions.push_back({kRebuilt, std::move(code), false});
    c.rebuilt = std::move(rebuilt);
    c.argc["Sleep"] = 1;
    Lane::finish(c, {});
    return c;
}

Lane::Vector input(std::vector<std::int64_t> args) {
    Lane::Vector v;
    v.args = std::move(args);
    v.args.resize(Lane::kArguments, 0);
    return v;
}

// A context whose original is `code` at 0x140001000, writable data at 0x140002000 (zeros), and one import slot (Sleep) at 0x140003000.
constexpr std::uint64_t kCode = 0x140001000, kData = 0x140002000, kSlot = 0x140003000;
Lane::Context made_of(Bytes code) {
    Lane::Context c;
    c.original.base = 0x140000000;
    c.original.end = 0x140004000;
    c.original.regions.push_back({kCode, std::move(code), false});
    c.original.regions.push_back({kData, Bytes(0x100, 0), true});
    c.original.regions.push_back({kSlot, Bytes(8, 0), false});
    c.original.slots[kSlot] = "Sleep";
    const std::uint64_t starts[] = {kCode};
    Lane::finish(c, starts);
    return c;
}
std::pair<std::uint64_t, std::uint64_t> span_of(const Lane::Context& c) { return {kCode, kCode + c.original.regions[0].bytes.size()}; }
// Whether some input takes the branch at `site` the way `taken` says.
bool takes(const Lane::Context& c, std::span<const Lane::Vector> inputs, std::uint64_t site, bool taken) {
    for (const Lane::Vector& v : inputs) {
        const auto t = Lane::trace(c, kCode, span_of(c), v);
        if (!t) continue;
        for (const auto& b : t->observation.branches)
            if (b.address == site && b.taken == taken) return true;
    }
    return false;
}

}  // namespace

CB_TEST("verify.lanes.win64.the_fixed_inputs_are_six_arguments_each", [] {
    const std::vector<Lane::Vector> v = Lane::vectors();
    CB_CHECK(v.size() >= 7);
    for (const Lane::Vector& x : v) CB_CHECK_EQ(x.args.size(), Lane::kArguments);
    // some point into the scratch memory, some of those at a memory of pointers
    CB_CHECK(std::ranges::any_of(v, [](const Lane::Vector& x) { return x.args[0] == static_cast<std::int64_t>(Lane::kScratchBase); }));
    CB_CHECK(std::ranges::any_of(v, [](const Lane::Vector& x) { return x.fill == Lane::Fill::Pointers; }));
    CB_CHECK(std::ranges::any_of(v, [](const Lane::Vector& x) { return x.fill == Lane::Fill::Zeros; }));
    for (const Lane::Fill f : {Lane::Fill::Lists, Lane::Fill::CountedLists})   // (each with the calls run and answered)
        for (const bool alone : {false, true}) CB_CHECK(std::ranges::any_of(v, [&](const Lane::Vector& x) { return x.fill == f && x.alone == alone; }));
});

CB_TEST("verify.lanes.win64.directed_inputs_aim_at_the_constants_the_code_compares_with", [] {
    // cmp ecx, 0x2a ; jne +2 ; sub edx, 5 ; cmp r8d, 1 ; ret       (1 and 0 tell nothing: left out)
    const Bytes code = {0x83, 0xF9, 0x2A, 0x75, 0x02, 0x83, 0xEA, 0x05, 0x41, 0x83, 0xF8, 0x01, 0xC3};
    const std::vector<Lane::Vector> d = Lane::directed(code, 0x140001000);
    CB_CHECK_EQ(d.size(), 6u);   // three for each constant: in every argument, beside pointers, and in every argument with the calls answered
    CB_CHECK_EQ(d[0].args[3], 0x2A);
    CB_CHECK_EQ(*d[0].stub_ret, 0x2A);
    CB_CHECK_EQ(d[1].args[0], static_cast<std::int64_t>(Lane::kScratchBase));
    CB_CHECK_EQ(d[1].args[1], 0x2A);
    CB_CHECK(d[2].alone && d[2].args == d[0].args);
    CB_CHECK_EQ(d[3].args[0], 5);
});

CB_TEST("verify.lanes.win64.directed_inputs_take_the_constants_a_test_compares_with_but_not_the_frames", [] {
    // sub rsp, 0x28 ; test cl, 0x40 ; ret
    const Bytes code = {0x48, 0x83, 0xEC, 0x28, 0xF6, 0xC1, 0x40, 0xC3};
    const std::vector<Lane::Vector> d = Lane::directed(code, 0x140001000);
    CB_CHECK_EQ(d.size(), 3u);
    CB_CHECK_EQ(d[0].args[0], 0x40);
});

CB_TEST("verify.lanes.win64.operands_are_read_as_capstone_writes_them", [] {
    const auto r = Lane::operand("r8d");
    CB_CHECK(r && r->kind == Lane::Operand::Kind::Reg && r->reg == "R8D" && r->size == 4);
    CB_CHECK_EQ(Lane::operand("-0x10")->imm, ~std::uint64_t{0xF});
    const auto m = Lane::operand("dword ptr [rcx + rdx*4 - 0x10]");
    CB_CHECK(m && m->kind == Lane::Operand::Kind::Mem && m->size == 4);
    CB_CHECK_EQ(m->base, "RCX");
    CB_CHECK_EQ(m->index, "RDX");
    CB_CHECK_EQ(m->scale, 4u);
    CB_CHECK_EQ(m->imm, ~std::uint64_t{0xF});
    CB_CHECK_EQ(Lane::operand("byte ptr [rip + 0x1f3e]")->base, "RIP");
    CB_CHECK(!Lane::operand("qword ptr gs:[0x30]"));   // (a segment's address: not read)
    CB_CHECK(!Lane::operand("xmm0"));
    CB_CHECK_EQ(Lane::operands("qword ptr [rax], 0").size(), 2u);
});

CB_TEST("verify.lanes.win64.conditions_are_read_off_the_flags", [] {
    constexpr std::uint64_t cf = 1, zf = 0x40, sf = 0x80, of = 0x800;
    CB_CHECK(*Lane::condition("e", zf, 0) && !*Lane::condition("ne", zf, 0));
    CB_CHECK(*Lane::condition("b", cf, 0) && !*Lane::condition("a", cf, 0) && *Lane::condition("be", zf, 0));
    CB_CHECK(*Lane::condition("l", sf, 0) && !*Lane::condition("l", sf | of, 0) && *Lane::condition("g", 0, 0));
    CB_CHECK(*Lane::condition("rcxz", 0, 0) && !*Lane::condition("rcxz", 0, 5));
    CB_CHECK(!Lane::condition("mp", 0, 0));
});

CB_TEST("verify.lanes.win64.an_input_is_the_same_after_a_trip_through_the_guided_search", [] {
    Lane::Vector v = input({1, 2, 3});
    v.stub_ret = 7;
    v.fill = Lane::Fill::Zeros;
    v.mem.push_back({Lane::kScratchBase + 8, Bytes{1, 2}});
    const Lane::Vector w = Lane::from_guided(Lane::to_guided(v));
    CB_CHECK(w.args == v.args && w.stub_ret == v.stub_ret && w.fill == v.fill && w.mem == v.mem);
    CB_CHECK(!Lane::from_guided(Lane::to_guided(input({}))).stub_ret);   // (no result set stays none)
});

CB_TEST("verify.lanes.win64.a_trace_has_the_branches_and_what_they_compared", [] {
    // cmp ecx, 0x2a ; jne +6 ; mov eax, 1 ; ret ; xor eax, eax ; ret
    const Lane::Context c = made_of({0x83, 0xF9, 0x2A, 0x75, 0x06, 0xB8, 0x01, 0x00, 0x00, 0x00, 0xC3, 0x31, 0xC0, 0xC3});
    const auto t = Lane::trace(c, kCode, span_of(c), input({5}));
    CB_CHECK(t && !t->faulted);
    CB_CHECK_EQ(t->observation.branches.size(), 1u);
    const auto& b = t->observation.branches[0];
    CB_CHECK_EQ(b.address, kCode + 3);
    CB_CHECK(b.taken);
    CB_CHECK(b.compare && b.compare->a == 5 && b.compare->b == 0x2A && b.compare->size == 4u);
});

CB_TEST("verify.lanes.win64.guided_inputs_turn_a_comparison_the_fixed_inputs_never_meet", [] {
    // cmp ecx, 0x1234567 ; jne +6 ; mov eax, 1 ; ret ; xor eax, eax ; ret
    const Lane::Context c = made_of({0x81, 0xF9, 0x67, 0x45, 0x23, 0x01, 0x75, 0x06, 0xB8, 0x01, 0x00, 0x00, 0x00, 0xC3, 0x31, 0xC0, 0xC3});
    const std::vector<Lane::Vector> seeds = Lane::vectors();
    CB_CHECK(!takes(c, seeds, kCode + 6, false));
    const std::vector<Lane::Vector> got = Lane::guided_inputs(c, span_of(c), seeds);
    CB_CHECK(takes(c, got, kCode + 6, false));
});

CB_TEST("verify.lanes.win64.guided_inputs_set_a_field_read_through_a_pointer_argument", [] {
    // mov rax, [rcx + 0x10] ; cmp dword ptr [rax + 8], 0x77 ; jne +3 ; xor eax, eax ; ret ; mov eax, 1 ; ret
    const Lane::Context c = made_of({0x48, 0x8B, 0x41, 0x10, 0x83, 0x78, 0x08, 0x77, 0x75, 0x03, 0x31, 0xC0, 0xC3, 0xB8, 0x01, 0x00, 0x00, 0x00, 0xC3});
    // only a pointer in the argument, to memory of pointers
    std::vector<Lane::Vector> seeds = {input({static_cast<std::int64_t>(Lane::kScratchBase)})};
    seeds[0].fill = Lane::Fill::Pointers;
    const auto first = Lane::trace(c, kCode, span_of(c), seeds[0]);
    CB_CHECK(first && !first->faulted);
    const std::vector<Lane::Vector> got = Lane::guided_inputs(c, span_of(c), seeds);
    CB_CHECK(takes(c, seeds, kCode + 8, true));
    CB_CHECK(takes(c, got, kCode + 8, false));                   // the field set to what it is compared with
});

CB_TEST("verify.lanes.win64.guided_inputs_set_what_one_call_answers", [] {
    // push rbx ; sub rsp, 0x20 ; call [Sleep] ; mov ebx, eax ; call [Sleep] ; cmp ebx, eax ; jne +6 ; mov eax, 1 ; jmp +2 ; xor eax, eax ; add rsp, 0x20 ; pop rbx ; ret
    const Lane::Context c = made_of({0x53, 0x48, 0x83, 0xEC, 0x20, 0xFF, 0x15, 0xF5, 0x1F, 0x00, 0x00, 0x89, 0xC3, 0xFF, 0x15, 0xED, 0x1F, 0x00, 0x00, 0x39, 0xC3, 0x75, 0x07,
                                     0xB8, 0x01, 0x00, 0x00, 0x00, 0xEB, 0x02, 0x31, 0xC0, 0x48, 0x83, 0xC4, 0x20, 0x5B, 0xC3});
    const std::vector<Lane::Vector> seeds = {input({})};   // (both calls answer 0: the jump is not taken)
    CB_CHECK(!takes(c, seeds, kCode + 0x15, true));
    CB_CHECK(takes(c, Lane::guided_inputs(c, span_of(c), seeds), kCode + 0x15, true));
});

CB_TEST("verify.lanes.win64.guided_inputs_reach_every_case_of_a_switch", [] {
    // 0x00 cmp ecx, 3 ; 0x03 ja 0x3a ; 0x05 lea rax, [rip + 0xe] (-> 0x1a, the table) ; 0x0c jmp qword ptr [rax + rcx*8]
    // 0x1a the table: four addresses, case k at 0x40 + 6k ; 0x3a default: mov eax, 9 ; ret ; 0x40 each case: mov eax, k ; ret
    Bytes code = {0x83, 0xF9, 0x03, 0x77, 0x35, 0x48, 0x8D, 0x05, 0x0E, 0x00, 0x00, 0x00, 0xFF, 0x24, 0xC8};
    code.resize(0x1A, 0xCC);
    for (std::uint64_t k = 0; k < 4; ++k) {
        const std::uint64_t to = kCode + 0x40 + 6 * k;
        for (int b = 0; b < 8; ++b) code.push_back(static_cast<std::uint8_t>(to >> (8 * b)));
    }
    for (const std::uint8_t k : {std::uint8_t{9}, std::uint8_t{0}, std::uint8_t{1}, std::uint8_t{2}, std::uint8_t{3}}) {
        const Bytes one = {0xB8, k, 0x00, 0x00, 0x00, 0xC3};
        code.insert(code.end(), one.begin(), one.end());
    }
    const Lane::Context c = made_of(code);
    const std::vector<Lane::Vector> seeds = {input({0}), input({7})};
    const std::vector<Lane::Vector> got = Lane::guided_inputs(c, span_of(c), seeds);
    std::set<std::uint64_t> reached;
    for (const Lane::Vector& v : got) {
        const auto t = Lane::trace(c, kCode, span_of(c), v);
        if (t) reached.insert(t->observation.reach.begin(), t->observation.reach.end());
    }
    for (std::uint64_t k = 1; k < 4; ++k) CB_CHECK(reached.contains(kCode + 0x40 + 6 * k));
});

CB_TEST("verify.lanes.win64.an_input_sets_memory_but_not_the_code", [] {
    // mov eax, [rcx] ; add eax, [rdx] ; ret
    const Lane::Context c = made_of({0x8B, 0x01, 0x03, 0x02, 0xC3});
    Lane::Vector v = input({static_cast<std::int64_t>(Lane::kScratchBase + 0x40), static_cast<std::int64_t>(kData)});
    v.mem.push_back({Lane::kScratchBase + 0x40, Bytes{5, 0, 0, 0}});
    v.mem.push_back({kData, Bytes{6, 0, 0, 0}});
    const compare::Fingerprint fp = Lane::fingerprint(c, kCode, v, false, false);
    CB_CHECK(!fp.err);
    CB_CHECK_EQ(*fp.ret, 11);
    // nor over a section that is not writable: the rebuilt DLL keeps its own copy of what is there (here: a `ret` over the code)
    v.mem.push_back({kCode, Bytes{0xC3}});
    CB_CHECK_EQ(*Lane::fingerprint(c, kCode, v, false, false).ret, 11);
});

CB_TEST("verify.lanes.win64.a_rebuilt_function_handed_to_an_import_is_the_original_function", [] {
    // the original: lea rcx, [rip + 0x7] (its own address + 0xe) ; jmp qword ptr [rip + 0x1fe9] (Sleep's slot) ; the rebuilt: the
    // same, with its own address
    const Bytes code = {0x48, 0x8D, 0x0D, 0x07, 0x00, 0x00, 0x00, 0xFF, 0x25, 0xF3, 0x1F, 0x00, 0x00, 0xCC, 0xC3};
    Lane::Context c = made_of(code);
    c.argc["Sleep"] = 1;
    constexpr std::uint64_t kAt = 0x150000000;
    Lane::Image rebuilt;
    rebuilt.base = kAt;
    rebuilt.end = kAt + 0x1000;
    rebuilt.regions.push_back({kAt, {0x48, 0x8D, 0x0D, 0x07, 0x00, 0x00, 0x00, 0xFF, 0x25, 0xF3, 0x2F, 0x00, 0xF0, 0xCC, 0xC3}, false});
    c.rebuilt = std::move(rebuilt);
    c.originals[kAt + 0xE] = kCode + 0xE;   // (the callback, rebuilt and original)
    const std::uint64_t starts[] = {kCode};
    Lane::finish(c, starts);
    const compare::Fingerprint a = Lane::fingerprint(c, kCode, input({}), false, true);
    const compare::Fingerprint b = Lane::fingerprint(c, kAt, input({}), true, true);
    CB_CHECK_EQ(a.deps.size(), 1u);
    CB_CHECK(a.deps == b.deps);
    CB_CHECK_EQ(a.deps[0], std::format("Sleep({:x})", kCode + 0xE));
});

CB_TEST("verify.lanes.win64.an_image_is_its_sections_and_import_slots", [] {
    const Lane::Image image = test_image();
    CB_CHECK_EQ(image.base, xt::kImageBase);
    CB_CHECK_EQ(image.end, xt::kImageBase + 0x4000);
    CB_CHECK_EQ(image.slots.size(), 1u);
    CB_CHECK_EQ(image.slots.at(xt::kImageBase + xt::kIat), "Sleep");
    CB_CHECK_EQ(image.regions.size(), 3u);   // the headers, .text, .rdata
});

CB_TEST("verify.lanes.win64.a_run_records_the_import_call_the_result_and_the_stack", [] {
    const Lane::Context c = context_with({0xC3});
    const compare::Fingerprint fp = Lane::fingerprint(c, xt::kImageBase + xt::kEntry, input({}), false, false,
                                                      std::pair{xt::kImageBase + xt::kEntry, xt::kImageBase + xt::kEntry + 0x1A});
    CB_CHECK(!fp.err);
    CB_CHECK_EQ(fp.exit, std::string(compare::kExitReturned));
    CB_CHECK_EQ(*fp.ret, 7);
    CB_CHECK_EQ(fp.deps.size(), 1u);
    CB_CHECK_EQ(fp.deps[0], "Sleep(64)");          // (as many arguments as the SDK declares: one)
    CB_CHECK_EQ(*fp.pop, 8);                       // the return address taken
    CB_CHECK(*fp.saved);
    CB_CHECK_EQ(fp.cov.size(), 6u);                // every instruction of the entry ran
    // what the import returns is the input's
    Lane::Vector v = input({});
    v.stub_ret = 5;
    CB_CHECK_EQ(*Lane::fingerprint(c, xt::kImageBase + xt::kEntry, v, false, false).ret, 7);
    CB_CHECK_EQ(*Lane::fingerprint(c, xt::kImageBase + xt::kAdd, input({30, 12}), false, false).ret, 42);
});

CB_TEST("verify.lanes.win64.a_fault_is_one_ending_and_a_runaway_is_truncated", [] {
    // ud2          and          jmp $
    const Lane::Context c = context_with({0x0F, 0x0B, 0x48, 0x8B, 0x04, 0x25, 0x00, 0x00, 0x00, 0xEB, 0xFE});
    const compare::Fingerprint fault = Lane::fingerprint(c, kRebuilt, input({}), true, false);
    CB_CHECK_EQ(fault.exit, "exception: fault");
    CB_CHECK(!fault.ret);
    const compare::Fingerprint spin = Lane::fingerprint(c, kRebuilt + 9, input({}), true, false);
    CB_CHECK(spin.truncated);
});

CB_TEST("verify.lanes.win64.a_run_stopped_by_the_clock_has_no_result", [] {
    Lane::Context c = context_with({0xEB, 0xFE});   // jmp $
    c.at_most = std::chrono::microseconds(1);
    CB_CHECK_THROWS_AS(lane_common::OutOfTime, Lane::fingerprint(c, kRebuilt, input({}), true, false));
    const store::Judgement made = lane_common::judged([&]() -> store::Judgement {
        (void)Lane::fingerprint(c, kRebuilt, input({}), true, false);
        return {store::Verdict::Equivalent, "", {}, {}};
    });
    CB_CHECK(lane_common::is_out_of_time(made));
    CB_CHECK(!lane_common::is_out_of_time(store::not_run()));
});

CB_TEST("verify.lanes.win64.a_rebuilt_function_that_does_the_same_is_equivalent_and_one_that_does_not_is_caught", [] {
    Lane::Item item;
    item.key = "140001020";
    item.va = xt::kImageBase + xt::kAdd;
    item.end = item.va + 4;
    item.rebuilt_va = kRebuilt;
    // lea eax, [rdx + rcx] ; ret            -- the same sum, written the other way round
    CB_CHECK(Lane::judge_function(context_with({0x8D, 0x04, 0x0A, 0xC3}), item).verdict == store::Verdict::Equivalent);
    // lea eax, [rcx + rdx + 1] ; ret        -- one more
    const store::Judgement off = Lane::judge_function(context_with({0x8D, 0x44, 0x11, 0x01, 0xC3}), item);
    CB_CHECK(off.verdict == store::Verdict::Divergent);
    CB_CHECK_EQ(off.reason, "ret-differs");
    // mov ebx, ecx ; lea eax, [rbx + rdx] ; ret     -- the right sum, RBX not handed back
    const store::Judgement saved = Lane::judge_function(context_with({0x8B, 0xD9, 0x8D, 0x04, 0x13, 0xC3}), item);
    CB_CHECK(saved.verdict == store::Verdict::Divergent);
    CB_CHECK_EQ(saved.reason, "registers-differ");
});

CB_TEST("verify.lanes.win64.the_tools_are_found_under_a_visual_studio_folder", [] {
    const fs::ScopedTempDir dir("cbw64");
    CB_CHECK(!Lane::find_tools({dir.path()}).has_value());
    for (const char* version : {"14.29.30133", "14.51.36231"}) {
        const std::filesystem::path bin = dir.path() / "18" / "Community" / "VC" / "Tools" / "MSVC" / version / "bin" / "Hostx64" / "x64";
        fs::make_dirs(bin);
        fs::write_text(bin / "cl.exe", "");
        fs::write_text(bin / "link.exe", "");
    }
    const auto tools = Lane::find_tools({dir.path()});
    CB_CHECK(tools.has_value());
    CB_CHECK(fs::to_text(tools->cl).find("14.51.36231") != std::string::npos);   // the newest
    CB_CHECK_EQ(tools->link.filename().string(), "link.exe");
});

CB_TEST("verify.lanes.win64.a_folder_with_clang_and_its_linker_serves_too", [] {
    const fs::ScopedTempDir dir("cbw64");
    const std::string exe = sys::kWindows ? ".exe" : "";
    fs::write_text(dir.path() / ("clang" + exe), "");
    CB_CHECK(!Lane::tools_in(dir.path()).has_value());
    fs::write_text(dir.path() / ("lld-link" + exe), "");
    const auto tools = Lane::tools_in(dir.path());
    CB_CHECK(tools.has_value() && tools->clang && tools->link == dir.path() / ("lld-link" + exe));
    // Visual C++'s, where the folder has both
    fs::write_text(dir.path() / "cl.exe", "");
    fs::write_text(dir.path() / "link.exe", "");
    CB_CHECK(Lane::tools_in(dir.path()).has_value() && !Lane::tools_in(dir.path())->clang);
});

CB_TEST("verify.lanes.win64.a_system_call_is_recorded_with_its_number_and_arguments_and_answered", [] {
    // mov r10, rcx ; mov eax, 0x55 ; syscall ; ret      -- a stub: every argument as its caller left them
    const Lane::Context c = made_of({0x4C, 0x8B, 0xD1, 0xB8, 0x55, 0x00, 0x00, 0x00, 0x0F, 0x05, 0xC3});
    Lane::Vector v = input({1, 2, 3, 4, 5, 6});
    v.stub_ret = 0x1234;
    const compare::Fingerprint fp = Lane::fingerprint(c, kCode, v, false, false);
    CB_CHECK(fp.ret.has_value() && *fp.ret == 0x1234);
    CB_CHECK(fp.deps.size() == 1 && fp.deps[0] == "syscall(55,1,2,3,4,5,6)");
    // called from a function of its own (a caller's frame): its number alone, the arguments' count not known
    // sub rsp, 0x28 ; call +5 (the stub) ; add rsp, 0x28 ; ret ; <the stub>
    const Lane::Context caller = made_of({0x48, 0x83, 0xEC, 0x28, 0xE8, 0x05, 0x00, 0x00, 0x00, 0x48, 0x83, 0xC4, 0x28, 0xC3,
                                          0x4C, 0x8B, 0xD1, 0xB8, 0x55, 0x00, 0x00, 0x00, 0x0F, 0x05, 0xC3});
    const compare::Fingerprint inner = Lane::fingerprint(caller, kCode, v, false, false);
    CB_CHECK(inner.deps.size() == 1 && inner.deps[0] == "syscall 55");
    Lane::Context known = caller;
    known.syscall_argc[0x55] = 2;   // (its declaration's two arguments)
    const compare::Fingerprint two = Lane::fingerprint(known, kCode, v, false, false);
    CB_CHECK(two.deps.size() == 1 && two.deps[0] == "syscall(55,1,2)");
});

CB_TEST("verify.lanes.win64.gs_is_the_thread_block_and_the_shared_user_data_is_there", [] {
    // mov rax, gs:[0x30] ; ret       -- the thread block's own address
    CB_CHECK_EQ(*Lane::fingerprint(made_of({0x65, 0x48, 0x8B, 0x04, 0x25, 0x30, 0x00, 0x00, 0x00, 0xC3}), kCode, input({}), false, false).ret,
                static_cast<std::int64_t>(Lane::kTebBase));
    // mov rax, gs:[0x60] ; mov rax, [rax + 0x10] ; ret     -- the process block's image base: the original's
    const Lane::Context c = made_of({0x65, 0x48, 0x8B, 0x04, 0x25, 0x60, 0x00, 0x00, 0x00, 0x48, 0x8B, 0x40, 0x10, 0xC3});
    CB_CHECK_EQ(*Lane::fingerprint(c, kCode, input({}), false, false).ret, static_cast<std::int64_t>(c.original.base));
    // movzx eax, byte ptr [0x7ffe0308] ; ret                -- how a system call is made: 0, `syscall`
    const compare::Fingerprint shared = Lane::fingerprint(made_of({0x0F, 0xB6, 0x04, 0x25, 0x08, 0x03, 0xFE, 0x7F, 0xC3}), kCode, input({}), false, false);
    CB_CHECK(shared.exit == compare::kExitReturned && shared.ret == 0);
});

CB_TEST("verify.lanes.win64.memory_is_there_wherever_the_code_reaches", [] {
    // mov rax, [rcx + 0x30] ; mov dword ptr [rcx + 0x100], edx ; ret
    const Lane::Context c = made_of({0x48, 0x8B, 0x41, 0x30, 0x89, 0x91, 0x00, 0x01, 0x00, 0x00, 0xC3});
    Lane::Vector v = input({0x12345000, 5});
    v.fill = Lane::Fill::Zeros;
    const compare::Fingerprint a = Lane::fingerprint(c, kCode, v, false, false);
    CB_CHECK_EQ(a.exit, std::string(compare::kExitReturned));
    CB_CHECK_EQ(*a.ret, 0);
    v.args[1] = 6;   // (what is stored there counts)
    CB_CHECK(Lane::fingerprint(c, kCode, v, false, false).writes != a.writes);
    v.mem.push_back({0x12345030, Bytes{9}});   // (and an input can set it)
    CB_CHECK_EQ(*Lane::fingerprint(c, kCode, v, false, false).ret, 9);
    // a read alone is no difference: xor eax, eax ; ret    and    mov rax, [rcx] ; xor eax, eax ; ret
    const compare::Fingerprint without = Lane::fingerprint(made_of({0x31, 0xC0, 0xC3}), kCode, v, false, false);
    const compare::Fingerprint with = Lane::fingerprint(made_of({0x48, 0x8B, 0x81, 0x00, 0x00, 0x10, 0x00, 0x31, 0xC0, 0xC3}), kCode, v, false, false);
    CB_CHECK(compare::first_difference(without, with) == compare::Difference::None);
});

CB_TEST("verify.lanes.win64.what_is_above_a_32_bit_result_is_not_compared", [] {
    const Lane::Context c = made_of({0x48, 0x89, 0xC8, 0xC3});   // mov rax, rcx ; ret
    const Lane::Vector v = input({-1});
    CB_CHECK_EQ(*Lane::fingerprint(c, kCode, v, false, 0).ret, -1);
    CB_CHECK_EQ(*Lane::fingerprint(c, kCode, v, false, Lane::kLowFourBytes).ret, 0xFFFFFFFF);
    CB_CHECK_EQ(*Lane::fingerprint(c, kCode, v, false, Lane::kNoResult).ret, 0);
});

CB_TEST("verify.lanes.win64.a_call_to_where_no_code_is_is_answered", [] {
    // sub rsp, 0x28 ; call rcx ; add eax, 1 ; add rsp, 0x28 ; ret
    const Lane::Context c = made_of({0x48, 0x83, 0xEC, 0x28, 0xFF, 0xD1, 0x83, 0xC0, 0x01, 0x48, 0x83, 0xC4, 0x28, 0xC3});
    for (const std::int64_t to : {static_cast<std::int64_t>(Lane::kScratchBase), std::int64_t{0x1234}, std::int64_t{0}}) {   // memory, nothing, a null pointer
        Lane::Vector v = input({to});
        v.stub_ret = 0x41;
        const compare::Fingerprint fp = Lane::fingerprint(c, kCode, v, false, false);
        CB_CHECK_EQ(fp.exit, std::string(compare::kExitReturned));
        CB_CHECK_EQ(*fp.ret, 0x42);
        CB_CHECK(fp.deps == std::vector<std::string>{std::format("call {:x}", to)});
    }
});

CB_TEST("verify.lanes.win64.a_function_by_itself_has_its_calls_recorded_with_what_they_pass", [] {
    // 0: sub rsp, 0x28 ; mov edx, 7 ; call 0x20 ; add eax, 1 ; add rsp, 0x28 ; ret      0x20: reads RCX and EDX, calls Sleep, gives back 3
    Bytes code = {0x48, 0x83, 0xEC, 0x28, 0xBA, 0x07, 0x00, 0x00, 0x00, 0xE8, 0x12, 0x00, 0x00, 0x00, 0x83, 0xC0, 0x01, 0x48, 0x83, 0xC4, 0x28, 0xC3};
    code.resize(0x20, 0xCC);
    for (const int b : {0x48, 0x83, 0xEC, 0x28, 0x01, 0x11, 0xFF, 0x15, 0xD4, 0x1F, 0x00, 0x00, 0xB8, 0x03, 0x00, 0x00, 0x00, 0x48, 0x83, 0xC4, 0x28, 0xC3}) code.push_back(static_cast<std::uint8_t>(b));
    Lane::Context c = made_of(code);
    c.argc["Sleep"] = 0;
    formats::pe_x64_arguments::Arguments reads;
    reads.integer = {8, 4, 0, 0};
    reads.calls = true;
    c.arguments[kCode] = reads;
    c.arguments[kCode + 0x20] = reads;
    const std::uint64_t starts[] = {kCode, kCode + 0x20};
    Lane::finish(c, starts);
    CB_CHECK_EQ(c.callees.size(), 2u);
    Lane::Vector v = input({0x20000000, 0x99});
    const compare::Fingerprint whole = Lane::fingerprint(c, kCode, v, false, false);
    CB_CHECK(whole.deps == std::vector<std::string>{"Sleep()"});
    CB_CHECK_EQ(*whole.ret, 4);
    v.alone = true;
    v.stub_ret = 0x10;
    const compare::Fingerprint alone = Lane::fingerprint(c, kCode, v, false, false);
    CB_CHECK(alone.deps == std::vector<std::string>{std::format("{:x}(20000000,7)", kCode + 0x20)});
    CB_CHECK_EQ(*alone.ret, 0x11);
    v.replies["0"] = 0x20;   // (this call answers something else)
    CB_CHECK_EQ(*Lane::fingerprint(c, kCode, v, false, false).ret, 0x21);
});

CB_TEST("verify.lanes.win64.an_import_that_returns_a_pointer_is_given_one", [] {
    CB_CHECK(Lane::is_pointer_type("LPVOID"));
    CB_CHECK(Lane::is_pointer_type("HANDLE"));
    CB_CHECK(Lane::is_pointer_type("const char *"));
    CB_CHECK(!Lane::is_pointer_type("BOOL"));
    CB_CHECK(!Lane::is_pointer_type("DWORD"));
    Lane::Context c = made_of({0xC3});
    c.pointer_results.insert("Sleep");
    Lane::Vector v = input({});
    v.stub_ret = 1;
    CB_CHECK_EQ(Lane::answer(c, "Sleep", v), Lane::kAnswerBase);
    CB_CHECK_EQ(Lane::answer(c, "Other", v), 1u);   // (not a pointer: what the input says)
    v.stub_ret = 0;
    CB_CHECK_EQ(Lane::answer(c, "Sleep", v), 0u);   // (null stays: the failure)
    v.stub_ret = static_cast<std::int64_t>(Lane::kScratchBase + 0x40);
    CB_CHECK_EQ(Lane::answer(c, "Sleep", v), Lane::kScratchBase + 0x40);
});

// A context whose original is the functions in `code`, each 0x20 bytes from the last, called as `how` says.
Lane::Context called_so(const std::vector<Bytes>& code, const std::vector<formats::pe_x64_arguments::Arguments>& how) {
    Bytes all;
    std::vector<std::uint64_t> starts;
    for (const Bytes& f : code) {
        starts.push_back(kCode + all.size());
        all.insert(all.end(), f.begin(), f.end());
        all.resize((all.size() + 0x1F) / 0x20 * 0x20, 0xCC);
    }
    Lane::Context c;
    c.original.base = 0x140000000;
    c.original.end = 0x140004000;
    c.original.regions.push_back({kCode, std::move(all), false});
    c.original.regions.push_back({kData, Bytes(0x100, 0), true});
    for (std::size_t k = 0; k < how.size(); ++k) c.arguments[starts[k]] = how[k];
    Lane::finish(c, starts);
    return c;
}

CB_TEST("verify.lanes.win64.a_system_v_function_is_called_as_its_convention_says", [] {
    formats::pe_x64_arguments::Arguments how;
    how.convention = formats::pe_x64_arguments::Convention::SystemV;
    // lea rax, [rdi + rsi*2] ; add rax, r9 ; add rax, [rsp+8] ; xor esi, esi ; xor edi, edi ; ret
    const Lane::Context c = called_so({{0x48, 0x8D, 0x04, 0x77, 0x4C, 0x01, 0xC8, 0x48, 0x03, 0x44, 0x24, 0x08, 0x31, 0xF6, 0x31, 0xFF, 0xC3}}, {how});
    Lane::Vector v = input({1, 2, 3, 4, 5, 6});
    v.args.push_back(100);
    const compare::Fingerprint fp = Lane::fingerprint(c, kCode, v, false, 0);
    CB_CHECK_EQ(*fp.ret, 1 + 4 + 6 + 100);
    CB_CHECK(fp.saved.value_or(false));   // (RSI and RDI are its own to use)
    // mov eax, edi ; mov edx, esi ; ret: its result is both
    how.pair = true;
    const Lane::Context two = called_so({{0x89, 0xF8, 0x89, 0xF2, 0xC3}}, {how});
    CB_CHECK(Lane::fingerprint(two, kCode, input({1, 2}), false, 0).ret != Lane::fingerprint(two, kCode, input({1, 3}), false, 0).ret);
    CB_CHECK(Lane::fingerprint(two, kCode, input({1, 2}), false, 0).ret == Lane::fingerprint(two, kCode, input({1, 2, 3}), false, 0).ret);
});

CB_TEST("verify.lanes.win64.the_parameters_a_functions_c_declares_narrow", [] {
    const auto got = Lane::narrow_parameters("/* note (a) */\nvoid f(int8 param_1,char param_2,uint1 *param_3,\n      xunknown2 param_4)\n\n{\n}", false);
    CB_CHECK_EQ(got.size(), 2u);
    CB_CHECK(got.at(1) == 1 && got.at(3) == 2);
    CB_CHECK_EQ(Lane::narrow_parameters("void f(int8 param_1,int4 param_2)\n\n{\n}", false).at(1), 4);
    CB_CHECK_EQ(Lane::narrow_parameters("void f(float8 param_1,uint1 param_2)\n\n{\n}", true).at(0), 1);
    CB_CHECK(Lane::narrow_parameters("void f(void)\n\n{\n}", true).empty());
});

CB_TEST("verify.lanes.win64.a_run_ends_at_a_call_that_never_returns", [] {
    formats::pe_x64_arguments::Arguments caller, callee;
    caller.calls = true;
    callee.returns = false;
    callee.integer[0] = 4;
    // mov ecx, 7 ; call +0x16 (0x20) ; (what stands behind it is not run: mov [0], eax)      then: nop x4 ; jmp $
    const Lane::Context c = called_so({{0xB9, 0x07, 0x00, 0x00, 0x00, 0xE8, 0x16, 0x00, 0x00, 0x00, 0x89, 0x04, 0x25, 0, 0, 0, 0}, {0x90, 0x90, 0x90, 0x90, 0xEB, 0xFE}}, {caller, callee});
    const compare::Fingerprint fp = Lane::fingerprint(c, kCode, input({}), false, 0);
    CB_CHECK_EQ(fp.exit, compare::kExitNeverReturns);
    CB_CHECK_EQ(fp.deps.size(), 1u);
    CB_CHECK_EQ(fp.deps[0], "140001020(7)");
});

CB_TEST("verify.lanes.win64.a_number_made_of_the_stacks_place_is_no_difference", [] {
    // lea rax, [rsp-16] ; not rax ; mov [0x40002000], rax ; ret    and the same from rsp-32; then one that stores a number of its own
    const auto stores = [](std::uint8_t below) { return Bytes{0x48, 0x8D, 0x44, 0x24, below, 0x48, 0xF7, 0xD0, 0x48, 0xA3, 0x00, 0x20, 0x00, 0x40, 0x01, 0x00, 0x00, 0x00, 0xC3}; };
    const auto differs = [&](Bytes rebuilt) {
        Lane::Context c = made_of(stores(0xF0));
        Lane::Image image;
        image.base = kRebuilt;
        image.end = kRebuilt + 0x1000;
        image.regions.push_back({kRebuilt, std::move(rebuilt), false});
        c.rebuilt = std::move(image);
        const std::uint64_t starts[] = {kCode};
        Lane::finish(c, starts);
        Lane::Item item;
        item.va = kCode, item.end = kCode + 19, item.rebuilt_va = kRebuilt;
        CB_CHECK(Lane::fingerprint(c, kCode, input({}), false, Lane::kNoResult).writes != Lane::fingerprint(c, kRebuilt, input({}), true, Lane::kNoResult).writes);
        return !Lane::differs_by_place_alone(c, item, input({}));
    };
    CB_CHECK(!differs(stores(0xE0)));
    CB_CHECK(differs({0x31, 0xC0, 0xFF, 0xC0, 0x48, 0xA3, 0x00, 0x20, 0x00, 0x40, 0x01, 0x00, 0x00, 0x00, 0xC3}));   // xor eax, eax ; inc eax ; mov [..], rax ; ret
});

CB_TEST("verify.lanes.win64.a_result_made_of_the_stacks_place_is_no_difference", [] {
    // lea rax, [rsp-16] ; not rax ; ret    and the same from rsp-32; then one that gives back a number of its own
    const auto gives = [](std::uint8_t below) { return Bytes{0x48, 0x8D, 0x44, 0x24, below, 0x48, 0xF7, 0xD0, 0xC3}; };
    const auto same = [&](Bytes rebuilt) {
        Lane::Context c = made_of(gives(0xF0));
        Lane::Image image;
        image.base = kRebuilt;
        image.end = kRebuilt + 0x1000;
        image.regions.push_back({kRebuilt, std::move(rebuilt), false});
        c.rebuilt = std::move(image);
        const std::uint64_t starts[] = {kCode};
        Lane::finish(c, starts);
        Lane::Item item;
        item.va = kCode, item.end = kCode + 9, item.rebuilt_va = kRebuilt;
        const compare::Fingerprint first = Lane::fingerprint(c, kCode, input({}), false, 0), made = Lane::fingerprint(c, kRebuilt, input({}), true, 0);
        CB_CHECK(first.ret != made.ret);
        return Lane::less_its_place(c, item, input({}), first, made).ret == first.ret;
    };
    CB_CHECK(same(gives(0xE0)));
    CB_CHECK(!same({0x31, 0xC0, 0xFF, 0xC0, 0xC3}));   // xor eax, eax ; inc eax ; ret
});

CB_TEST("verify.lanes.win64.what_the_original_never_set_is_no_difference", [] {
    const auto judged = [&](Bytes original, Bytes rebuilt, const formats::pe_x64_arguments::Arguments* how = nullptr) {
        Lane::Item item;
        item.va = kCode, item.end = kCode + original.size(), item.rebuilt_va = kRebuilt;
        Lane::Context c = made_of(std::move(original));
        if (how != nullptr) c.arguments.emplace(kCode, *how);
        Lane::Image image;
        image.base = kRebuilt;
        image.end = kRebuilt + 0x1000;
        image.regions.push_back({kRebuilt, std::move(rebuilt), false});
        c.rebuilt = std::move(image);
        const std::uint64_t starts[] = {kCode};
        Lane::finish(c, starts);
        const compare::Fingerprint first = Lane::fingerprint(c, kCode, input({}), false, 0), made = Lane::fingerprint(c, kRebuilt, input({}), true, 0);
        CB_CHECK(compare::first_difference(first, made) != compare::Difference::None);
        return std::pair{first, Lane::less_its_garbage(c, item, input({}), first, made)};
    };
    const Bytes nothing = {0x31, 0xC0, 0xC3};   // xor eax, eax ; ret
    const auto passes = [](const auto& both) { return compare::first_difference(both.first, both.second) == compare::Difference::None; };
    CB_CHECK(passes(judged({0x48, 0x89, 0xD8, 0xC3}, nothing)));                                  // mov rax, rbx ; ret
    CB_CHECK(!passes(judged({0x6A, 0x05, 0x58, 0xC3}, nothing)));                                 // push 5 ; pop rax ; ret
    // mov rax, rbx ; and eax, 0xFF ; ret: a part of it
    CB_CHECK(passes(judged({0x48, 0x89, 0xD8, 0x25, 0xFF, 0x00, 0x00, 0x00, 0xC3}, nothing)));
    // test bl, bl ; js forward ; xor eax, eax ; ret ; push 1 ; pop rax ; ret: what it does hangs on it, and the number with it
    const auto decided = judged({0x84, 0xDB, 0x78, 0x03, 0x31, 0xC0, 0xC3, 0x6A, 0x01, 0x58, 0xC3}, nothing);
    CB_CHECK(passes(decided));
    // two words of which the second has what no caller gave: each is looked at for itself
    formats::pe_x64_arguments::Arguments how;
    how.convention = formats::pe_x64_arguments::Convention::SystemV;
    how.pair = true;
    const Bytes other_high = {0x31, 0xC0, 0xBA, 0x07, 0x00, 0x00, 0x00, 0xC3};                       // xor eax, eax ; mov edx, 7 ; ret
    CB_CHECK(passes(judged({0x31, 0xC0, 0xC3}, other_high, &how)));                                  // xor eax, eax ; ret
    CB_CHECK(!passes(judged({0xB0, 0x01, 0xC3}, other_high, &how)));                                 // mov al, 1 ; ret: the first is another
    how.integer[2] = 8;
    CB_CHECK(!passes(judged({0x31, 0xC0, 0xC3}, other_high, &how)));                                 // (the second is what it was given)
    how.integer[2] = 0;
    // push rax ; mov ecx, 5 ; call next ; next: pop rdx ; pop rdx ; xor eax, eax ; mov rdx, rcx ; ret: a register a call need not keep, after one
    CB_CHECK(passes(judged({0x50, 0xB9, 0x05, 0x00, 0x00, 0x00, 0xE8, 0x00, 0x00, 0x00, 0x00, 0x5A, 0x5A, 0x31, 0xC0, 0x48, 0x89, 0xCA, 0xC3}, other_high, &how)));
});

}  // namespace cb::verify::lanes
