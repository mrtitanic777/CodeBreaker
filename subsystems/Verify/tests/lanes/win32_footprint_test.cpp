// Tests of what of a program a function's runs can depend on (verify/lanes/win32_footprint.cpp), on a small program made here.
#include <memory>

#include "core/testing.hpp"
#include "verify/lanes/win32_internal.hpp"

namespace {

using cb::Bytes;
using cb::emulate::emulator::LoadedModule;
using cb::emulate::native_trace::TraceRecord;
using cb::verify::lanes::Win32Footprints;

constexpr std::uint32_t kBase = 0x401000;

void put32(Bytes& code, std::size_t at, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) code[at + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(v >> (8 * i));
}

// Six functions of 0x20 bytes, `nop` where nothing is said:
//   0x00 calls 0x20; 0x20 ends; 0x40 holds the address of the table's second entry in 0x60; the table holds 0x80; 0x80 ends; 0xA0 calls the import
//   whose slot is 0x500000.
std::shared_ptr<LoadedModule> program() {
    auto m = std::make_shared<LoadedModule>();
    m->va0 = kBase;
    m->code = Bytes(0xC0, 0x90);
    m->ranges = {{kBase, kBase + 0xC0}};
    for (std::uint32_t at = 0; at < 0xC0; at += 0x20) m->functions[at] = at + 0x20;
    m->code[4] = 0xE8;
    put32(m->code, 5, 0x20 - 9);
    m->code[0x42] = 0xBE;
    put32(m->code, 0x43, kBase + 0x64);
    put32(m->code, 0x64, kBase + 0x80);
    m->code[0xA0] = 0xFF;
    m->code[0xA1] = 0x15;
    put32(m->code, 0xA2, 0x500000);
    m->imports[0x500000] = {"KERNEL32.dll", "Sleep"};
    return m;
}

Win32Footprints of(std::shared_ptr<const LoadedModule> m, const std::string& surroundings = "same", std::int64_t argc = 1) {
    return Win32Footprints(std::move(m), surroundings, [argc](std::string_view, std::string_view) { return std::optional<std::int64_t>(argc); });
}

std::string digest(const Win32Footprints& f, std::uint32_t at) { return f.of(kBase + at).digest; }

}  // namespace

CB_TEST("verify.win32.a_footprint_is_the_code_a_function_leads_to", [] {
    const Win32Footprints f = of(program());
    using Places = std::vector<std::pair<std::uint64_t, std::uint64_t>>;
    CB_CHECK(f.of(kBase).places == (Places{{kBase, kBase + 0x40}}));                                      // itself and what it calls
    CB_CHECK(f.of(kBase + 0x20).places == (Places{{kBase + 0x20, kBase + 0x40}}));
    CB_CHECK(f.of(kBase + 0x40).places == (Places{{kBase + 0x40, kBase + 0xA0}}));                        // through a table
    CB_CHECK(f.of(kBase + 0x48).places == f.of(kBase + 0x40).places);                                     // (an address inside it)
    CB_CHECK(f.of(kBase + 0x1000).digest.empty());                                                        // not in the program
});

CB_TEST("verify.win32.a_footprint_changes_with_what_it_holds_and_with_nothing_else", [] {
    const Win32Footprints before = of(program());
    const auto changed = [](std::size_t at) {
        auto m = program();
        m->code[at] ^= 1;
        return of(m);
    };
    const Win32Footprints callee = changed(0x3F), far = changed(0x9F);
    CB_CHECK_NE(digest(callee, 0x00), digest(before, 0x00));   // the caller of what changed
    CB_CHECK_NE(digest(callee, 0x20), digest(before, 0x20));
    CB_CHECK_EQ(digest(callee, 0x40), digest(before, 0x40));
    CB_CHECK_EQ(digest(callee, 0xA0), digest(before, 0xA0));
    CB_CHECK_NE(digest(far, 0x40), digest(before, 0x40));      // behind the table
    CB_CHECK_EQ(digest(far, 0x00), digest(before, 0x00));
    // the first bytes of what follows a function are read with its last instruction
    CB_CHECK_NE(digest(changed(0x41), 0x20), digest(before, 0x20));

    // what every run is given: the imports, where the variables are, another function's end moved into it, the arguments an import removes
    auto import = program();
    import->imports[0x500000].name = "Beep";
    CB_CHECK_NE(digest(of(import), 0x00), digest(before, 0x00));
    CB_CHECK_NE(digest(of(program(), "other"), 0x00), digest(before, 0x00));
    auto longer = program();
    longer->functions.erase(0x20);
    longer->functions[0x00] = 0x40;
    CB_CHECK_NE(digest(of(longer), 0x00), digest(before, 0x00));
    const Win32Footprints argc = of(program(), "same", 2);
    CB_CHECK_NE(digest(argc, 0xA0), digest(before, 0xA0));
    CB_CHECK_EQ(digest(argc, 0x00), digest(before, 0x00));     // (it calls no import)
});

CB_TEST("verify.win32.a_run_that_used_more_of_the_program_is_seen_to_have_left_the_footprint", [] {
    const Win32Footprints f = of(program());
    const auto& own = f.of(kBase);
    const auto holds = [&](auto&& change) {
        TraceRecord r;
        r.mnemonics[kBase] = "nop";
        r.mnemonics[kBase + 0x3F] = "ret";
        change(r);
        return f.holds(own, r);
    };
    CB_CHECK(holds([](TraceRecord&) {}));
    CB_CHECK(holds([](TraceRecord& r) { r.mnemonics[0x200000] = "nop"; }));                    // not the program's code
    CB_CHECK(!holds([](TraceRecord& r) { r.mnemonics[kBase + 0x40] = "nop"; }));               // ran on
    CB_CHECK(holds([](TraceRecord& r) { r.watched.push_back({kBase + 0x3C, kBase + 0x40}); }));
    CB_CHECK(!holds([](TraceRecord& r) { r.watched.push_back({kBase + 0x3E, kBase + 0x42}); }));   // read across its end
    CB_CHECK(!holds([](TraceRecord& r) { r.watched.push_back({kBase - 2, kBase + 2}); }));         // and across the start of the code
    CB_CHECK(!holds([](TraceRecord& r) { r.lean_writes.push_back({kBase + 0x80, 4, 0, 0}); }));
    CB_CHECK(!holds([](TraceRecord& r) { r.writes_seen = 5; }));                               // writes that were not recorded
    CB_CHECK(!f.holds(f.of(0x1000), TraceRecord{}));                                           // no footprint holds nothing
});
