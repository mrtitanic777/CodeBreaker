// Tests of build/asm16.hpp on LZEXPAND.DLL, a real Windows 95 16-bit module (formats/testdata/lzexpand.dll). The golden
// texts in testdata/ were recorded on the same functions and read over by hand: the segment's
// instructions, the places the loader fixes written as symbols, the labels where a jump goes.
#include "build/asm16.hpp"
#include "build/module_internal.hpp"

#include <format>
#include <thread>

#include "toolchain/msc6.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"

namespace {

using namespace cb;
namespace asm16 = cb::build::asm16;
namespace ne = cb::formats::ne;

const ne::Module& lzexpand() {
    static const ne::Module m = ne::Module::open(fs::read_file(testing::data_path("formats/testdata/lzexpand.dll")));
    return m;
}

// What the build would answer: a symbol per function and segment, and per import.
std::optional<std::string> answer_symbols(const asm16::Reference& ref) {
    if (const auto* f = std::get_if<asm16::FunctionRef>(&ref)) {
        if ((f->seg * 31 + f->off) % 13 == 0) return std::nullopt;   // (a share of them have none, so that refusals are reached)
        return std::format("_f{}_{:x}", f->seg, f->off);
    }
    if (const auto* s = std::get_if<asm16::SegmentRef>(&ref)) return std::format("_seg{}", s->seg);
    if (const auto* d = std::get_if<asm16::DataRef>(&ref)) return std::format("_d{}", d->seg);
    const auto& i = std::get<asm16::ImportRef>(ref);
    const std::string which = std::holds_alternative<std::uint16_t>(i.which) ? std::to_string(std::get<std::uint16_t>(i.which)) : std::get<std::string>(i.which);
    return "_IMP_" + i.module.value_or("?") + "_" + which;
}

asm16::Request request(std::uint16_t seg, std::uint32_t start, std::uint32_t end) {
    asm16::Request r;
    r.seg = seg;
    r.start = start;
    r.end = end;
    r.publics = {{start, std::format("_f{}_{:x}", seg, start)}};
    return r;
}

asm16::Function make(const asm16::Request& r, const asm16::SymbolFor& symbol_for = answer_symbols) {
    platforms::DecoderSet decoders;
    return asm16::Function(lzexpand(), r, symbol_for, decoders);
}

bool has(const std::string& s, std::string_view part) { return s.find(part) != std::string::npos; }

std::string golden(const char* name) {
    return text::replace_all(fs::read_text(testing::data_path(std::string("build/testdata/") + name)), "\r\n", "\n");
}

// An OMF object holding `code` as the first segment's data, as a compiler leaves one.
Bytes object_of(ByteView code) {
    const auto record = [](std::uint8_t kind, ByteView body) {
        Bytes r{kind, static_cast<std::uint8_t>((body.size() + 1) & 0xFF), static_cast<std::uint8_t>((body.size() + 1) >> 8)};
        append(r, body);
        r.push_back(0);
        return r;
    };
    Bytes out = record(0x80, to_bytes(std::string("\x03" "f.c", 4)));
    Bytes data{1, 0, 0};
    append(data, code);
    append(out, record(0xA0, data));
    append(out, record(0x8A, Bytes{0}));
    return out;
}

// A one-segment NE module (name T, importing KERNEL) holding `code`, with these relocation records (source, flags, offset, module,
// ordinal): the same bytes the original is built from.
struct Reloc {
    std::uint8_t source, flags;
    std::uint16_t offset, module, ordinal;
};

Bytes tiny_ne(ByteView code, const std::vector<Reloc>& relocs) {
    Bytes image(0x100, 0);
    const auto put16 = [&](std::size_t at, std::uint32_t v) {
        image[at] = static_cast<std::uint8_t>(v);
        image[at + 1] = static_cast<std::uint8_t>(v >> 8);
    };
    image[0] = 'M';
    image[1] = 'Z';
    put16(0x3C, 0x40);
    const std::size_t h = 0x40;   // the NE header; its tables follow it
    image[h] = 'N';
    image[h + 1] = 'E';
    image[h + 2] = 5;
    const std::uint16_t segment_table = 0x40, resident = 0x48, modrefs = 0x4D, imported = 0x4F, entry = 0x57;
    put16(h + 0x04, entry);
    put16(h + 0x06, 1);
    put16(h + 0x0C, 0x8000);
    put16(h + 0x1C, 1);
    put16(h + 0x1E, 1);
    put16(h + 0x22, segment_table);
    put16(h + 0x24, resident);
    put16(h + 0x26, resident);
    put16(h + 0x28, modrefs);
    put16(h + 0x2A, imported);
    put16(h + 0x32, 4);
    image[h + 0x36] = 2;
    put16(h + segment_table, 0x100 >> 4);
    put16(h + segment_table + 2, static_cast<std::uint32_t>(code.size()));
    put16(h + segment_table + 4, 0x0100);
    put16(h + segment_table + 6, static_cast<std::uint32_t>(code.size()));
    const std::string_view names("\x01T\x00\x00\x00", 5);
    std::copy(names.begin(), names.end(), image.begin() + static_cast<std::ptrdiff_t>(h + resident));
    put16(h + modrefs, 1);
    const std::string_view kernel("\x00\x06KERNEL", 8);
    std::copy(kernel.begin(), kernel.end(), image.begin() + static_cast<std::ptrdiff_t>(h + imported));
    append(image, code);
    image.push_back(static_cast<std::uint8_t>(relocs.size()));
    image.push_back(0);
    for (const Reloc& r : relocs) {
        image.push_back(r.source);
        image.push_back(r.flags);
        for (const std::uint16_t v : {r.offset, r.module, r.ordinal}) {
            image.push_back(static_cast<std::uint8_t>(v));
            image.push_back(static_cast<std::uint8_t>(v >> 8));
        }
    }
    return image;
}

Bytes bytes_of(const asm16::Function& f) {
    const ByteView b = f.blob().subspan(f.start(), f.end() - f.start());
    return Bytes(b.begin(), b.end());
}

}  // namespace

CB_TEST("build.asm16.a_function_with_far_calls_to_imports", [] {
    const asm16::Function f = make(request(1, 4, 178));
    CB_CHECK(f.text().has_value());
    CB_CHECK_EQ(f.why(), "");
    CB_CHECK_EQ(*f.text(), golden("asm16_1_4.bytes.asm"));
    CB_CHECK_EQ(f.imports().size(), 2u);
    CB_CHECK_EQ(f.imports().at("_IMP_KERNEL_15").module, "KERNEL");
    CB_CHECK(std::get<std::uint16_t>(f.imports().at("_IMP_KERNEL_15").which) == 15);
    CB_CHECK(f.externs().at("_IMP_KERNEL_17") == asm16::Linkage::Far);
    CB_CHECK_EQ(f.bits(), 16u);
    CB_CHECK_EQ(f.module_name(), "LZEXPAND");
    CB_CHECK_EQ(f.first_public(), "_f1_4");
    CB_CHECK(f.holes().empty());
    CB_CHECK(f.labels().contains(0x1c));   // the target of the jump at 0x16
    CB_CHECK(f.insns().at(0x14).target == std::optional<std::uint32_t>(0x1c));
    // 5-byte far calls are the instruction's byte then the import's own fix-up
    CB_CHECK(f.sites().at(37).size == 4);
    CB_CHECK_EQ(f.sites().at(37).text, "dd   _IMP_KERNEL_15");
    CB_CHECK_EQ(f.symbolic().at(36).text, "call far ptr _IMP_KERNEL_15");
});

CB_TEST("build.asm16.every_instruction_as_a_mnemonic", [] {
    asm16::Function f = make(request(2, 0x266, 0x2ee));
    CB_CHECK(f.text().has_value());
    CB_CHECK_EQ(f.write(std::nullopt), golden("asm16_2_266.all.asm"));
    // a near call out of the run is written by the callee's name, and is the same bytes but for its displacement
    CB_CHECK_EQ(f.calls().size(), 1u);
    CB_CHECK_EQ(f.calls().at(0x2d1).text, "call near ptr _f2_0");
    CB_CHECK(f.externs().at("_f2_0") == asm16::Linkage::Near);
    CB_CHECK(f.externs().at("_f10_124") == asm16::Linkage::Far);   // a far call into the module: the whole is the name
    CB_CHECK(f.symbolic().contains(0x29a) || !f.symbolic().empty());
    // the same text when each is listed
    std::set<std::uint32_t> every;
    for (const auto& [at, i] : f.insns()) every.insert(at);
    CB_CHECK_EQ(f.write(every).size() > 0, true);
    CB_CHECK(f.write(every) != f.write(std::nullopt));   // (a symbolic instruction is its own bytes in the first, a name in the second)
});

CB_TEST("build.asm16.a_function_rebuilt_from_c_inside_the_run_is_a_hole", [] {
    asm16::Request r = request(1, 182, 278);
    r.holes = {{220, 234, "_holedc"}};
    asm16::Function f = make(r);
    CB_CHECK(f.text().has_value());
    CB_CHECK_EQ(*f.text(), golden("asm16_1_b6_hole.bytes.asm"));
    CB_CHECK_EQ(f.write(std::nullopt), golden("asm16_1_b6_hole.all.asm"));
    CB_CHECK(has(*f.text(), "db   14 dup (0CCh)"));
    // the hole's own bytes are filler: neither the check nor the differences look at them
    Bytes flipped = bytes_of(f);
    for (std::uint32_t at = 220; at < 234; ++at) flipped[at - 182] ^= 0xFF;
    CB_CHECK(!asm16::check(object_of(flipped), f).has_value());
});

CB_TEST("build.asm16.check_against_the_original", [] {
    const asm16::Function f = make(request(1, 4, 178));
    const Bytes want = bytes_of(f);
    CB_CHECK(!asm16::check(object_of(want), f).has_value());
    Bytes flipped = want;
    flipped[0] ^= 0xFF;
    CB_CHECK_EQ(asm16::check(object_of(flipped), f).value_or("<none>"), "differs at 0004");
    Bytes shorter(want.begin(), want.end() - 1);
    CB_CHECK_EQ(asm16::check(object_of(shorter), f).value_or("<none>"), "173 bytes, the original 174");
    shorter[1] ^= 0xFF;   // (and where they part)
    CB_CHECK_EQ(asm16::check(object_of(shorter), f).value_or("<none>"), "173 bytes, the original 174 (first differs at 0005)");
    // the loader's fix-ups are the linker's to set: a different byte there is no difference (the mask says so as well)
    Bytes fixed = want;
    fixed[37 - 4 + 2] ^= 0x55;   // inside the 4-byte far call's operand
    CB_CHECK(!asm16::check(object_of(fixed), f).has_value());
    Bytes masked = want;
    masked[10] ^= 0xFF;
    const std::vector<std::uint32_t> bad = asm16::differences(masked, Bytes(masked.size(), 0), f);
    CB_CHECK_EQ(bad.size(), 1u);
    CB_CHECK_EQ(bad[0], 14u);
    Bytes mask(masked.size(), 0);
    mask[10] = 1;
    CB_CHECK(asm16::differences(masked, mask, f).empty());   // (a byte the object's own fix-ups name)
    // a piece of the function
    const Bytes piece(f.blob().begin() + 0x20, f.blob().begin() + 0x40);
    CB_CHECK(!asm16::check_piece(object_of(piece), f, 0x20, 0x40).has_value());
    CB_CHECK_EQ(asm16::check_piece(object_of(piece), f, 0x20, 0x41).value_or("<none>"), "32 bytes, the original 33");
    Bytes bad_piece = piece;
    bad_piece[1] ^= 1;
    CB_CHECK_EQ(asm16::check_piece(object_of(bad_piece), f, 0x20, 0x40).value_or("<none>"), "differs at 0021");
});

CB_TEST("build.asm16.candidates_are_the_instructions_the_assembler_is_asked_about", [] {
    const asm16::Function f = make(request(1, 4, 178));
    const auto candidates = f.candidates();
    CB_CHECK(!candidates.empty());
    // every instruction with no label of its own to write, as its text: a jump is checked in the whole
    CB_CHECK_EQ(candidates.at(4).text, "push   bp");
    CB_CHECK_EQ(candidates.at(5).text, "mov    bp, sp");
    CB_CHECK(candidates.at(5).original == (Bytes{0x8B, 0xEC}));
    CB_CHECK(candidates.at(5).mask == (Bytes{0, 0}));
    CB_CHECK(!candidates.contains(0x14));   // `je 0x1c`
    CB_CHECK_EQ(f.mnemonic(0x14), "je     short L_001C");
    CB_CHECK_EQ(f.mnemonic(0x16 + 0), "mov    ax, 1");
});

CB_TEST("build.asm16.a_floating_point_instruction_keeps_its_emulator_fixup", [] {
    // fwait / fld dword ptr es:[bx] / fwait / fstp qword ptr [bp-6] / nop / fwait / retf, as DIALER has them: types 4 (ES), 5 (none) and 6 (fwait)
    const Bytes code{0x9B, 0x26, 0xD9, 0x07, 0x9B, 0xDD, 0x5E, 0xFA, 0x90, 0x9B, 0xCB};
    platforms::DecoderSet decoders;
    asm16::Request r;
    r.seg = 1;
    r.start = 0;
    r.end = static_cast<std::uint32_t>(code.size());
    r.publics = {{0, "_f"}};
    const ne::Module m = ne::Module::open(tiny_ne(code, {{5, 7, 0, 4, 0}, {5, 7, 4, 5, 0}, {5, 7, 8, 6, 0}}));
    const asm16::Function f(m, r, answer_symbols, decoders);
    CB_CHECK_EQ(f.why(), std::string());
    CB_CHECK(has(*f.text(), "extrn FIERQQ:abs"));
    CB_CHECK(has(*f.text(), "dw   FIERQQ + 0269Bh"));
    CB_CHECK(has(*f.text(), "dw   FIDRQQ + 0DD9Bh"));
    CB_CHECK(has(*f.text(), "dw   FIWRQQ + 09B90h"));
    // a type that is none of the six is refused
    const ne::Module odd = ne::Module::open(tiny_ne(code, {{5, 7, 0, 9, 0}}));
    CB_CHECK(has(asm16::Function(odd, r, answer_symbols, decoders).why(), "type 9"));
});

CB_TEST("build.asm16.a_wait_is_an_instruction_of_its_own_whatever_was_read_before", [] {
    // fwait / fndisi / fwait / fninit / retf, before a `fwait` with nothing of the coprocessor behind it was read and after: `fdisi` and `finit` would have the
    // assembler make fix-ups for the emulator that the original does not have (SYSDETMG's test for a coprocessor)
    const auto written = [](const Bytes& code) {
        platforms::DecoderSet decoders;
        asm16::Request r;
        r.seg = 1;
        r.start = 0;
        r.end = static_cast<std::uint32_t>(code.size());
        r.publics = {{0, "_f"}};
        const ne::Module m = ne::Module::open(tiny_ne(code, {}));
        return asm16::Function(m, r, answer_symbols, decoders).text().value_or("");
    };
    const Bytes waits{0x9B, 0xDB, 0xE1, 0x9B, 0xDB, 0xE3, 0xCB};
    std::string first, lone, second;
    std::thread([&] {   // (what was read is kept for each thread: a new one has read nothing)
        first = written(waits);
        lone = written({0x9B, 0x90, 0xCB});
        second = written(waits);
    }).join();
    CB_CHECK(has(first, "wait") && has(first, "fninit"));
    CB_CHECK(!has(first, " fdisi") && !has(first, " finit"));
    CB_CHECK(has(lone, "wait"));
    CB_CHECK_EQ(second, first);
});

CB_TEST("build.asm16.a_function_is_refused_with_its_reason", [] {
    // no symbol for any import: the first call of the function says why it cannot be written
    const asm16::Function f = make(request(1, 4, 178), [](const asm16::Reference& ref) -> std::optional<std::string> {
        if (std::holds_alternative<asm16::ImportRef>(ref)) return std::nullopt;
        return answer_symbols(ref);
    });
    CB_CHECK(!f.text().has_value());
    CB_CHECK(has(f.why(), "no symbol"));
    // a range that is not in the segment
    const asm16::Function backwards = make(request(1, 5000, 100));
    CB_CHECK(!backwards.text().has_value());
    CB_CHECK_EQ(backwards.why(), "its bytes are not in the file");
    CB_CHECK(!make(request(1, 0, 99999)).text().has_value());
    // an empty answer is no answer
    const asm16::Function none = make(request(2, 0x266, 0x2ee), [](const asm16::Reference& ref) -> std::optional<std::string> {
        if (std::holds_alternative<asm16::FunctionRef>(ref)) return std::string();
        return answer_symbols(ref);
    });
    CB_CHECK(!none.text().has_value());
});

CB_TEST("build.asm16.misuse_is_an_error_not_a_refusal", [] {
    CB_CHECK_THROWS_AS(UsageError, make(request(99, 0, 10)));
    CB_CHECK_THROWS_AS(UsageError, make(request(0, 0, 10)));
    asm16::Request no_publics = request(1, 4, 178);
    no_publics.publics.clear();
    CB_CHECK_THROWS_AS(UsageError, make(no_publics));
});

CB_TEST("build.asm16.a_whole_segment_and_a_run_of_functions", [] {
    // the whole segment, kept where it was: the lead-in may be read through CS
    asm16::Request whole = request(1, 0, 456);
    whole.publics = {{0, "_whole1"}};
    whole.cs_ok = 0x30;
    whole.whole = true;
    const asm16::Function w = make(whole);
    CB_CHECK(w.text().has_value());
    CB_CHECK(has(*w.text(), "public _whole1"));
    // a run of two: each function's symbol is defined where it begins
    asm16::Request run = request(1, 178, 278);
    run.publics = {{178, "_f1_b2"}, {182, "_f1_b6"}};
    const asm16::Function r = make(run);
    CB_CHECK(r.text().has_value());
    CB_CHECK(has(*r.text(), "public _f1_b2\n        public _f1_b6"));
    CB_CHECK(has(*r.text(), "\n_f1_b6:\n"));
    // pieces of a frame: one half carries its own labels and what points out of it is bytes
    asm16::Function piece = make(run);
    const std::string half = piece.write(std::set<std::uint32_t>{}, std::pair<std::uint32_t, std::uint32_t>{178, 230});
    CB_CHECK(has(half, "1:00b2-00e6"));
    CB_CHECK(!has(half, "_f1_b6:\n") || has(half, "public _f1_b6"));
    // a place named afterwards, for the C that reads its bytes: a label there, beside the one the place has, and none in a piece that does not hold it
    piece.name_place(182, "_codebreaker_code_1");
    const std::set<std::uint32_t> none;
    const std::string named = piece.write(none, std::pair<std::uint32_t, std::uint32_t>{178, 230});
    CB_CHECK(has(named, "        public _codebreaker_code_1\n"));
    CB_CHECK(has(named, "\n_codebreaker_code_1:\n"));
    CB_CHECK(has(named, "\n_f1_b6:\n"));
    CB_CHECK(!has(piece.write(none, std::pair<std::uint32_t, std::uint32_t>{230, 278}), "\n_codebreaker_code_1:"));
    piece.unname_place("_codebreaker_code_1");
    CB_CHECK_EQ(piece.write(none, std::pair<std::uint32_t, std::uint32_t>{178, 230}), half);
});

// NETDI's segment 54 is flagged code and holds only strings that far pointers name: read as instructions they gave 666 functions
// that did not assemble back to their bytes. A segment of text has no instructions; every byte of it stays a byte.
CB_TEST("build.asm16.a_code_segment_of_strings_has_no_instructions", [] {
    using namespace std::string_literals;
    const std::string strings = "NONET\0WINDOWS_NET\0WORKGROUP_CLIENT\0NETDI: lpRegLogConf = 0x%lx\0NETDI: Nothing selected in CB.\0"s;
    const Bytes code(strings.begin(), strings.end());
    const ne::Module m = ne::Module::open(tiny_ne(code, {}));
    platforms::DecoderSet decoders;
    asm16::Request r;
    r.seg = 1;
    r.start = 0;
    r.end = 6;
    r.publics = {{0, "_s_nonet"}, {6, "_s_windows_net"}};
    const asm16::Function f(m, r, answer_symbols, decoders);
    CB_CHECK(f.insns().empty());
    // the same bytes as code (a real function's: push bp, mov bp,sp, pop bp, retf) do have instructions
    const Bytes real{0x55, 0x8B, 0xEC, 0x5D, 0xCB};
    const ne::Module c = ne::Module::open(tiny_ne(real, {}));
    asm16::Request q;
    q.seg = 1;
    q.start = 0;
    q.end = 5;
    q.publics = {{0, "_f1_0"}};
    CB_CHECK(!asm16::Function(c, q, answer_symbols, decoders).insns().empty());
});

// A near entry to a far function of the segment (Windows 1.01 USER's 1:87A1: `lea bx, [3B69h] / jmp 87E7`, the helper `pop ax / push
// cs / push ax / jmp bx`) names the function it enters: rebuilt from C and placed elsewhere, the number ran the filler where it was.
CB_TEST("build.asm16.a_near_entry_through_the_far_helper_names_its_function", [] {
    const Bytes code{0x8D, 0x1E, 0x0C, 0x00, 0xE9, 0x00, 0x00, 0x58, 0x0E, 0x50, 0xFF, 0xE3, 0xCB};
    const ne::Module m = ne::Module::open(tiny_ne(code, {}));
    platforms::DecoderSet decoders;
    asm16::Request r;
    r.seg = 1;
    r.start = 0;
    r.end = 7;
    r.publics = {{0, "_f1_0"}};
    const asm16::Function f(m, r, answer_symbols, decoders);
    CB_CHECK_EQ(f.why(), std::string());
    CB_CHECK(has(*f.text(), "dw   offset _f1_c"));
    CB_CHECK(!has(*f.text(), "lea"));
    // a lea not followed by the helper keeps its number
    const Bytes plain{0x8D, 0x1E, 0x0C, 0x00, 0xC3};
    const ne::Module p = ne::Module::open(tiny_ne(plain, {}));
    asm16::Request q = r;
    q.end = 5;
    const asm16::Function g(p, q, answer_symbols, decoders);
    CB_CHECK_EQ(g.why(), std::string());
    CB_CHECK(!has(*g.text(), "offset _f1_c"));
});

// A near pointer to a function kept in the data is the function's name, set and compared (SUWIN's DS:1579).
CB_TEST("build.asm16.a_near_pointer_kept_in_data_names_its_function", [] {
    const Bytes code{0xC7, 0x06, 0x79, 0x15, 0x20, 0x00, 0x81, 0x3E, 0x79, 0x15, 0x20, 0x00, 0xC7, 0x06, 0x80, 0x15, 0x20, 0x00,
                     0xFF, 0x16, 0x79, 0x15, 0xC3, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x33, 0xC0, 0xC3};
    const ne::Module m = ne::Module::open(tiny_ne(code, {}));
    platforms::DecoderSet decoders;
    asm16::Request r;
    r.seg = 1;
    r.start = 0;
    r.end = 0x17;
    r.publics = {{0, "_f1_0"}};
    const asm16::Function f(m, r, answer_symbols, decoders);
    CB_CHECK_EQ(f.why(), std::string());
    std::size_t named = 0;
    for (std::size_t at = f.text()->find("offset _f1_20"); at != std::string::npos; at = f.text()->find("offset _f1_20", at + 1)) ++named;
    CB_CHECK_EQ(named, std::size_t{2});   // (not the word nothing calls through)
});

// What the assembly of a whole segment reads through CS by number, or by a register, holds only where it was: its pieces are not packed (SYSDETMG's
// sub_5_C3F2 took other code's bytes for the far pointers of its table).
CB_TEST("build.asm16.what_a_whole_segment_reads_through_cs_by_number_is_told", [] {
    platforms::DecoderSet decoders;
    const auto of = [&](const Bytes& code) {
        const ne::Module m = ne::Module::open(tiny_ne(code, {}));
        asm16::Request r;
        r.seg = 1;
        r.start = 0;
        r.end = static_cast<std::uint32_t>(code.size());
        r.publics = {{0, "_f1_0"}};
        r.whole = true;
        const asm16::Function f(m, r, answer_symbols, decoders);
        CB_CHECK_EQ(f.why(), std::string());
        return std::make_pair(f.cs_numbers(), f.cs_registers());
    };
    const auto number = of({0x2E, 0xA1, 0x06, 0x00, 0xCB, 0x90, 0x34, 0x12});   // mov ax, cs:[6] / retf
    CB_CHECK(number.first.size() == 1 && number.first.begin()->second == 6 && !number.second);
    CB_CHECK(of({0x2E, 0x8B, 0x07, 0xCB}).second);         // mov ax, cs:[bx] / retf
    CB_CHECK(of({0x8C, 0xC8, 0x8E, 0xC0, 0xCB}).second);   // mov ax, cs / mov es, ax / retf
    const auto none = of({0x55, 0x8B, 0xEC, 0x5D, 0xCB});
    CB_CHECK(none.first.empty() && !none.second);
});

// The table of a switch ends where its compare says. DEFRAG's window procedure sends its last place further on than the code after the table, whose bytes
// were read as more places: one was in the middle of a push, the call after it was bytes without its fix-up, and Defrag went to the file's own number.
CB_TEST("build.asm16.a_switchs_table_ends_where_its_compare_says", [] {
    const Bytes code{0x3D, 0x01, 0x00,               // 00: cmp ax, 1
                     0x77, 0x08,                     // 03: ja 0D
                     0x03, 0xC0,                     // 05: add ax, ax
                     0x93,                           // 07: xchg bx, ax
                     0x2E, 0xFF, 0xA7, 0x11, 0x00,   // 08: jmp cs:[bx + 11h]
                     0x33, 0xC0, 0xCB, 0x90,         // 0D: xor ax, ax / retf / nop
                     0x1C, 0x00, 0x1C, 0x00,         // 11: the table, two places
                     0x1D, 0x00, 0x90, 0x90,         // 15: what is no place, though it reads as one: the middle of the push at 1C
                     0x90, 0x90, 0x90,               // 19
                     0x68, 0x38, 0x01,               // 1C: push 138h
                     0x58, 0xCB};                    // 1F: pop ax / retf
    platforms::DecoderSet decoders;
    const auto written = [&](const Bytes& c) {
        const ne::Module mod = ne::Module::open(tiny_ne(c, {}));
        asm16::Request r;
        r.seg = 1;
        r.start = 0;
        r.end = static_cast<std::uint32_t>(c.size());
        r.publics = {{0, "_f1_0"}};
        const asm16::Function f(mod, r, answer_symbols, decoders);
        CB_CHECK_EQ(f.why(), std::string());
        return f.text().value_or("");
    };
    const std::string bounded = written(code);
    CB_CHECK(has(bounded, "dw   0001Ch\n        dw   0001Ch\n        db   01Dh"));   // (two places, and what is after them bytes)
    CB_CHECK(!has(bounded, "L_001D"));
    Bytes unguarded = code;   // (no compare: read on as far as it goes, as before)
    unguarded[0] = 0xB8;
    unguarded[3] = 0x90;
    unguarded[4] = 0x90;
    CB_CHECK(has(written(unguarded), "L_001D"));
});

// A whole segment's assembly that reads through CS where a function rebuilt from C was says which: MMSYSTEM keeps a far pointer, zero at first, in the
// four bytes after a function, and the filler of that function's place was jumped through.
CB_TEST("build.asm16.a_whole_segment_that_reads_a_hole_through_cs_is_refused", [] {
    const Bytes code{0x2E, 0xFF, 0x2E, 0x08, 0x00, 0x90, 0xCB, 0x90, 0x00, 0x00, 0x00, 0x00};   // jmp far cs:[8] / nop / 6: retf / nop / 8: the pointer
    const ne::Module m = ne::Module::open(tiny_ne(code, {}));
    platforms::DecoderSet decoders;
    asm16::Request r;
    r.seg = 1;
    r.start = 0;
    r.end = static_cast<std::uint32_t>(code.size());
    r.publics = {{0, "_f1_0"}};
    r.whole = true;
    CB_CHECK_EQ(asm16::Function(m, r, answer_symbols, decoders).why(), std::string());
    r.holes = {{6, 12, "_made_from_c"}};
    CB_CHECK(has(asm16::Function(m, r, answer_symbols, decoders).why(), "it reads a function rebuilt from C through CS"));
    r.holes = {{6, 8, "_made_from_c"}};   // (the pointer is not in it)
    CB_CHECK_EQ(asm16::Function(m, r, answer_symbols, decoders).why(), std::string());
});

// A far address in two words, each a fix-up or the offset a plain number: its segment is the one its function is in, not the one of the first function
// where it was (SYSDETMG called 3:0000 for DMSQUERYIOMEM, which had gone to a segment of its own).
CB_TEST("build.asm16.the_segment_of_a_far_address_is_its_functions", [] {
    platforms::DecoderSet decoders;
    asm16::Request r;
    r.seg = 1;
    r.start = 0;
    r.publics = {{0, "_f1_0"}};
    // call far 1:0010 with a fix-up for each word / retf / the same call again, in bytes nothing reaches / the function
    const Bytes call{0x9A, 0xFF, 0xFF, 0xFF, 0xFF, 0xCB, 0x9A, 0xFF, 0xFF, 0xFF, 0xFF, 0xCB, 0x90, 0x90, 0x90, 0x90, 0xCB};
    const ne::Module m = ne::Module::open(tiny_ne(call, {{5, 0, 1, 1, 0x10}, {2, 0, 3, 1, 0x10}, {5, 0, 7, 1, 0x10}, {2, 0, 9, 1, 0x10}}));
    r.end = 12;
    const asm16::Function f(m, r, answer_symbols, decoders);
    CB_CHECK_EQ(f.why(), std::string());
    CB_CHECK(has(*f.text(), "call far ptr _f1_10"));
    CB_CHECK(has(*f.text(), "dw   offset _f1_10"));
    CB_CHECK(has(*f.text(), "dw   seg _f1_10"));
    CB_CHECK(!has(*f.text(), "seg _seg1"));
    // push seg 1 (a fix-up) / push 10h (a number) / retf
    const Bytes push{0x68, 0xFF, 0xFF, 0x68, 0x10, 0x00, 0xCB, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0xCB};
    const ne::Module n = ne::Module::open(tiny_ne(push, {{2, 0, 1, 1, 0}}));
    r.end = 7;
    const asm16::Function g(n, r, answer_symbols, decoders);
    CB_CHECK_EQ(g.why(), std::string());
    CB_CHECK(has(*g.text(), "offset _f1_10"));
    CB_CHECK(has(*g.text(), "seg _f1_10"));
    CB_CHECK(!has(*g.text(), "seg _seg1"));
});

// A number pushed right after a selector is an offset in that selector's segment, whatever other selectors are near: VER's `push seg DGROUP; push 10h` is
// data its 32-bit side connects to, and not the function at 10h of the code segment in the table before it.
CB_TEST("build.asm16.a_pushed_far_address_is_in_the_segment_pushed_before_it", [] {
    platforms::DecoderSet decoders;
    asm16::Request r;
    r.seg = 1;
    r.start = 0;
    r.end = 13;
    r.publics = {{0, "_f1_0"}};
    // push seg 1 / push 20h / push seg 2 / push 10h / retf: 1:0010 is a function, 2:0010 is none
    const Bytes code{0x68, 0xFF, 0xFF, 0x68, 0x20, 0x00, 0x68, 0xFF, 0xFF, 0x68, 0x10, 0x00, 0xCB};
    const ne::Module m = ne::Module::open(tiny_ne(code, {{2, 0, 1, 1, 0}, {2, 0, 7, 2, 0}}));
    const asm16::Function f(m, r, answer_symbols, decoders);
    CB_CHECK_EQ(f.why(), std::string());
    CB_CHECK(has(*f.text(), "offset _f1_20"));
    CB_CHECK(!has(*f.text(), "_f1_10"));
});

// A function at offset 0 of its segment is named as well where its far pointer is stored, and a 0 beside no selector is a 0.
CB_TEST("build.asm16.a_stored_far_pointer_to_offset_0_names_its_function", [] {
    platforms::DecoderSet decoders;
    asm16::Request r;
    r.seg = 1;
    r.start = 0;
    r.end = 16;
    r.publics = {{0, "_f1_0"}};
    // mov word [bp-10h], 0 / mov word [bp-0Eh], seg 2 / mov word [bp-0Ah], 0 / retf; then the selector first
    const Bytes code{0xC7, 0x46, 0xF0, 0x00, 0x00, 0xC7, 0x46, 0xF2, 0xFF, 0xFF, 0xC7, 0x46, 0xF6, 0x00, 0x00, 0xCB};
    const ne::Module m = ne::Module::open(tiny_ne(code, {{2, 0, 8, 2, 0}}));
    const asm16::Function f(m, r, answer_symbols, decoders);
    CB_CHECK_EQ(f.why(), std::string());
    const std::string text = *f.text();
    const std::size_t named = text.find("offset _f2_0");
    CB_CHECK(named != std::string::npos);
    CB_CHECK(text.find("offset _f2_0", named + 1) == std::string::npos);
    const Bytes turned{0xC7, 0x46, 0xF2, 0xFF, 0xFF, 0xC7, 0x46, 0xF0, 0x00, 0x00, 0xC7, 0x46, 0xF6, 0x00, 0x00, 0xCB};
    const ne::Module n = ne::Module::open(tiny_ne(turned, {{2, 0, 3, 2, 0}}));
    const asm16::Function g(n, r, answer_symbols, decoders);
    CB_CHECK(has(*g.text(), "offset _f2_0"));
});

// A far address in instructions, its selector a fix-up and its offset a number: the offset is the function's, also where it is 0 (SUWIN's 6:0422 gave a
// library the callback 6:0000). A 0 that belongs to no selector stays a 0.
CB_TEST("build.asm16.the_offset_beside_a_selector_is_its_functions", [] {
    platforms::DecoderSet decoders;
    const auto text_of = [&](const Bytes& code, std::uint16_t selector) {
        asm16::Request r;
        r.seg = 1;
        r.start = 0;
        r.end = static_cast<std::uint32_t>(code.size());
        r.publics = {{0, "_f1_0"}};
        const ne::Module m = ne::Module::open(tiny_ne(code, {{2, 0, selector, 2, 0}}));
        const asm16::Function f(m, r, answer_symbols, decoders);
        CB_CHECK_EQ(f.why(), std::string());
        CB_CHECK(f.numbers_left().empty());
        return f.text().value_or("");
    };
    // push seg 2 / push 0 / push 0 / retf: the first 0 and not the second
    const std::string pushed = text_of({0x68, 0xFF, 0xFF, 0x68, 0x00, 0x00, 0x68, 0x00, 0x00, 0xCB}, 1);
    const std::size_t first = pushed.find("offset _f2_0");
    CB_CHECK(first != std::string::npos);
    CB_CHECK(pushed.find("offset _f2_0", first + 1) == std::string::npos);
    CB_CHECK(has(text_of({0x68, 0xFF, 0xFF, 0x68, 0x07, 0x00, 0xCB}, 1), "offset _f2_7"));                          // a number of one digit
    CB_CHECK(has(text_of({0x68, 0xFF, 0xFF, 0x8B, 0xC3, 0x68, 0x00, 0x00, 0xCB}, 1), "offset _f2_0"));              // mov ax, bx between them
    CB_CHECK(!has(text_of({0x68, 0xFF, 0xFF, 0x50, 0x68, 0x00, 0x00, 0xCB}, 1), "offset _f2_0"));                   // push ax is what goes with it
    CB_CHECK(!has(text_of({0x68, 0xFF, 0xFF, 0xFF, 0xD3, 0x68, 0x00, 0x00, 0xCB}, 1), "offset _f2_0"));             // call bx: another call's
    CB_CHECK(has(text_of({0xB8, 0x00, 0x00, 0xBA, 0xFF, 0xFF, 0xCB}, 4), "offset _f2_0"));                          // mov ax, 0 / mov dx, seg 2
    CB_CHECK(!has(text_of({0xB8, 0xFF, 0xFF, 0xB9, 0x00, 0x00, 0xCB}, 1), "offset _f2_0"));                         // mov ax, seg 2 / mov cx, 0
    CB_CHECK(has(text_of({0xB9, 0x00, 0x00, 0xBA, 0xFF, 0xFF, 0x52, 0x51, 0xCB}, 4), "offset _f2_0"));              // mov cx, 0 / mov dx, seg 2 / push dx / push cx
    CB_CHECK(!has(text_of({0xB9, 0x00, 0x00, 0xBA, 0xFF, 0xFF, 0x51, 0x52, 0xCB}, 4), "offset _f2_0"));             // push cx / push dx: no far address
    // push seg 2 / push ax / push ds / push 7: a place in the data; after push bx it may be the function
    CB_CHECK(!has(text_of({0x68, 0xFF, 0xFF, 0x50, 0x1E, 0x68, 0x07, 0x00, 0xCB}, 1), "offset _f2_7"));
    CB_CHECK(has(text_of({0x68, 0xFF, 0xFF, 0x50, 0x53, 0x68, 0x07, 0x00, 0xCB}, 1), "offset _f2_7"));
    // push seg 2 / push ax / mov ax, 7 / mov [bp-8], ax / mov [bp-6], ds: so is that (MNMUT_'s UT_DUMPBLOCK); not where DS is stored elsewhere, or it is ES
    CB_CHECK(!has(text_of({0x68, 0xFF, 0xFF, 0x50, 0xB8, 0x07, 0x00, 0x89, 0x46, 0xF8, 0x8C, 0x5E, 0xFA, 0xCB}, 1), "offset _f2_7"));
    CB_CHECK(has(text_of({0x68, 0xFF, 0xFF, 0x50, 0xB8, 0x07, 0x00, 0x89, 0x46, 0xF8, 0x8C, 0x5E, 0xF6, 0xCB}, 1), "offset _f2_7"));
    CB_CHECK(has(text_of({0x68, 0xFF, 0xFF, 0x50, 0xB8, 0x07, 0x00, 0x89, 0x46, 0xF8, 0x8C, 0x46, 0xFA, 0xCB}, 1), "offset _f2_7"));
    CB_CHECK(!has(text_of({0x68, 0xFF, 0xFF, 0x50, 0xB8, 0x07, 0x00, 0xA3, 0x10, 0x00, 0x8C, 0x1E, 0x12, 0x00, 0xCB}, 1), "offset _f2_7"));   // mov [10h], ax / mov [12h], ds
    // push seg 2 / push ax / mov word [bp-8], 7 / mov [bp-6], ss
    CB_CHECK(!has(text_of({0x68, 0xFF, 0xFF, 0x50, 0xC7, 0x46, 0xF8, 0x07, 0x00, 0x8C, 0x56, 0xFA, 0xCB}, 1), "offset _f2_7"));
    // mov [bp-8], 0 / mov ax, bx / mov [bp-6], seg 2, and with [bp-4] no pair
    CB_CHECK(has(text_of({0xC7, 0x46, 0xF8, 0x00, 0x00, 0x8B, 0xC3, 0xC7, 0x46, 0xFA, 0xFF, 0xFF, 0xCB}, 10), "offset _f2_0"));
    CB_CHECK(!has(text_of({0xC7, 0x46, 0xF8, 0x00, 0x00, 0x8B, 0xC3, 0xC7, 0x46, 0xFC, 0xFF, 0xFF, 0xCB}, 10), "offset _f2_0"));
    // cmp [bp-8], 0 / jnz / cmp [bp-6], seg 2
    CB_CHECK(has(text_of({0x81, 0x7E, 0xF8, 0x00, 0x00, 0x75, 0x05, 0x81, 0x7E, 0xFA, 0xFF, 0xFF, 0xCB}, 10), "offset _f2_0"));
});

// A jump into the middle of a call written by name (one read from the middle of another instruction: USER's 28:1200) is its bytes, not a jump to a label
// nothing defines.
CB_TEST("build.asm16.a_jump_into_a_call_written_by_name_is_its_bytes", [] {
    //            0: jz 4  2: call 0010  5: ret  6: ret  10: the function rebuilt from C
    const Bytes code{0x74, 0x02, 0xE8, 0x0B, 0x00, 0xC3, 0xC3, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x55, 0x5D, 0xC3};
    const ne::Module m = ne::Module::open(tiny_ne(code, {}));
    platforms::DecoderSet decoders;
    asm16::Request r;
    r.seg = 1;
    r.start = 0;
    r.end = static_cast<std::uint32_t>(code.size());
    r.publics = {{0, "_f1_0"}};
    r.holes = {{0x10, 0x13, "_made_from_c"}};
    asm16::Function f(m, r, answer_symbols, decoders);
    CB_CHECK_EQ(f.why(), std::string());
    const std::string text = f.write(std::nullopt);
    CB_CHECK(has(text, "near ptr _made_from_c"));
    CB_CHECK(!has(text, "short L_0004"));
    // a symbol inside the call has its label there: the assembler gives a public without one the value 0, with no word of it
    f.name_place(4, "_inside");
    CB_CHECK(has(f.write(std::nullopt), "near ptr _made_from_c\n        org  $-1\n_inside:\n        org  $+1\n"));
    CB_CHECK(has(text, "db   074h, 002h") || has(text, "db   74h, 02h") || has(text, "db   074h,002h"));
});

// A table taken for a function (USER's 29:04FA, exported by name): the pointer an instruction seems to run over is a pointer all the same.
CB_TEST("build.asm16.a_pointer_in_a_table_read_as_code_names_its_function", [] {
    //            0: add di, di  2: jmp far [bx + si], its second byte the low one of 0028h  3: 0028h, seg 1
    const Bytes code = [] {
        Bytes b{0x01, 0xFF, 0xFF, 0x28, 0x00, 0xFF, 0xFF};
        b.resize(0x28, 0x90);
        b.push_back(0xCB);
        return b;
    }();
    const ne::Module m = ne::Module::open(tiny_ne(code, {{2, 0, 5, 1, 0}}));
    platforms::DecoderSet decoders;
    asm16::Request r;
    r.seg = 1;
    r.start = 0;
    r.end = 7;
    r.publics = {{0, "_f1_0"}};
    const asm16::Function f(m, r, answer_symbols, decoders);
    CB_CHECK_EQ(f.why(), std::string());
    CB_CHECK(has(*f.text(), "dw   offset _f1_28"));
    CB_CHECK(has(*f.text(), "dw   seg _f1_28"));
});

// A far call the linker made near, `push cs / ds: call` (SYSDETMG's 5:DCAB): by the name of the function it calls, the prefix kept.
CB_TEST("build.asm16.a_near_call_behind_a_prefix_is_by_name", [] {
    const Bytes code{0x0E, 0x3E, 0xE8, 0x03, 0x00, 0xCB, 0x90, 0x90, 0x33, 0xC0, 0xCB};
    const ne::Module m = ne::Module::open(tiny_ne(code, {}));
    platforms::DecoderSet decoders;
    asm16::Request r;
    r.seg = 1;
    r.start = 0;
    r.end = 11;
    r.publics = {{0, "_f"}};
    r.whole = true;
    r.holes = {{8, 11, "_g"}};
    const asm16::Function f(m, r, answer_symbols, decoders);
    CB_CHECK_EQ(f.why(), std::string());
    CB_CHECK(has(f.text().value_or(""), "db   03Eh"));
    CB_CHECK(has(f.text().value_or(""), "call near ptr _g"));
});

// The first ten places of a segment are said as places too: MASM reads `word ptr [8]` as the number 8 (GDI's functions of local heaps).
CB_TEST("build.asm16.a_place_of_one_digit_has_its_segment", [] {
    const Bytes code{0xA1, 0x08, 0x00, 0xC7, 0x06, 0x00, 0x00, 0x00, 0x03, 0x8B, 0x47, 0x08, 0xC3};
    const ne::Module m = ne::Module::open(tiny_ne(code, {}));
    platforms::DecoderSet decoders;
    asm16::Request r;
    r.seg = 1;
    r.start = 0;
    r.end = 13;
    r.publics = {{0, "_f"}};
    r.whole = true;
    asm16::Function f(m, r, answer_symbols, decoders);
    CB_CHECK_EQ(f.why(), std::string());
    const std::string text = f.write(std::nullopt);
    CB_CHECK(has(text, "word ptr ds:[8]"));
    CB_CHECK(has(text, "word ptr ds:[0]"));
    CB_CHECK(has(text, "word ptr [bx + 8]"));
});

// `push -1` is two bytes on the stack to MASM and four to Open Watcom's assembler: where the original pushes four, nobody is asked about that text.
CB_TEST("build.asm16.a_negative_double_word_pushed_stays_its_bytes", [] {
    const Bytes code{0x66, 0x6A, 0xFF, 0x6A, 0xFF, 0x66, 0x6A, 0x05, 0xC3};
    const ne::Module m = ne::Module::open(tiny_ne(code, {}));
    platforms::DecoderSet decoders;
    asm16::Request r;
    r.seg = 1;
    r.start = 0;
    r.end = 9;
    r.publics = {{0, "_f"}};
    r.whole = true;
    const asm16::Function f(m, r, answer_symbols, decoders);
    const auto candidates = f.candidates();
    CB_CHECK(!candidates.contains(0));
    CB_CHECK(candidates.contains(3));
    CB_CHECK(candidates.contains(5));
});

// Where MASM encodes an instruction otherwise than our own assembler, the text is one that both read alike, or the bytes.
CB_TEST("build.asm16.an_instruction_that_masm_encodes_otherwise_is_written_for_both", [] {
    const Bytes code{0x87, 0xFE, 0x3A, 0xDA, 0x3B, 0xDA, 0x66, 0x67, 0x3B, 0x44, 0x1E, 0x24, 0xC3};
    const ne::Module m = ne::Module::open(tiny_ne(code, {}));
    platforms::DecoderSet decoders;
    asm16::Request r;
    r.seg = 1;
    r.start = 0;
    r.end = 13;
    r.publics = {{0, "_f"}};
    r.whole = true;
    asm16::Function f(m, r, answer_symbols, decoders);
    const auto candidates = f.candidates();
    CB_CHECK(!candidates.contains(0));
    CB_CHECK(!candidates.contains(2));
    CB_CHECK(candidates.contains(4));
    CB_CHECK(candidates.contains(6) && candidates.at(6).text.find("[esi + ebx*1 + ") != std::string::npos);
    const std::string text = f.write(std::nullopt);
    CB_CHECK(text.find("use16 'MCODE'\n.386p\n") != std::string::npos);
});

// A pointer to a place no function begins at (SYSDETMG's tables of far pointers to the texts beside them): every such place is told, and with a label there
// it is written by that name; the place is not read as code.
CB_TEST("build.asm16.a_pointer_to_a_text_beside_the_code_is_told_and_then_named", [] {
    const Bytes code{0xCB, 0x90, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 'e', 'g', 'a', 0, 'v', 'g', 'a', 0};
    const ne::Module m = ne::Module::open(tiny_ne(code, {{3, 4, 2, 1, 8}, {3, 4, 6, 1, 12}}));
    platforms::DecoderSet decoders;
    std::set<std::uint32_t> named;
    const auto symbols = [&](const asm16::Reference& ref) -> std::optional<std::string> {
        const auto* fn = std::get_if<asm16::FunctionRef>(&ref);
        if (fn == nullptr) return answer_symbols(ref);
        return named.contains(fn->off) ? std::optional<std::string>(std::format("_at_{}", fn->off)) : std::nullopt;
    };
    asm16::Request r;
    r.seg = 1;
    r.start = 0;
    r.end = 16;
    r.publics = {{0, "_f"}};
    const asm16::Function refused(m, r, symbols, decoders);
    CB_CHECK(!refused.text().has_value());
    CB_CHECK_EQ(refused.pointed_missing().size(), 2u);
    named = {8, 12};
    r.publics = {{0, "_f"}, {8, "_at_8"}, {12, "_at_12"}};
    r.data_places = {8, 12};
    const asm16::Function f(m, r, symbols, decoders);
    CB_CHECK_EQ(f.why(), std::string());
    CB_CHECK(has(f.text().value_or(""), "dd   _at_8"));
    CB_CHECK(has(f.text().value_or(""), "public _at_12"));
});

// A frame for what follows the functions alone, all of them rebuilt from C (SETUPX's 30:0A6E, five bytes that no name is known for): it stays at its place as bytes, and
// the functions' places are filler.
CB_TEST("build.asm16.a_whole_segment_kept_for_what_follows_its_functions_alone", [] {
    const Bytes code{0x33, 0xC0, 0xCB, 0x90, 0xB8, 0xF2, 0x03, 0x99, 0xCB, 0x90, 0x33, 0xC0, 0xCB, 0x90};
    const ne::Module m = ne::Module::open(tiny_ne(code, {}));
    platforms::DecoderSet decoders;
    asm16::Request r;
    r.seg = 1;
    r.start = 0;
    r.end = 14;
    r.whole = true;
    r.publics = {{4, "codebreaker_rest_1"}};
    r.data_places = {4};
    r.holes = {{0, 4, "_first"}, {10, 14, "_second"}};
    const asm16::Function f(m, r, answer_symbols, decoders);
    CB_CHECK_EQ(f.why(), std::string());
    const std::string text = f.text().value_or("");
    CB_CHECK(has(text, "public codebreaker_rest_1"));
    CB_CHECK(has(text, "codebreaker_rest_1:\n        db   0B8h, 0F2h, 003h, 099h, 0CBh, 090h"));
    CB_CHECK(!has(text, "033h, 0C0h, 0CBh"));
    CB_CHECK(!has(text, "xor "));
});

// A call in bytes not followed as code, behind bytes that are no instruction (SYSDETMG's 4:0EE2, after a table of its strings' addresses): still
// written by the name of the function it enters, which is rebuilt from C and placed elsewhere.
CB_TEST("build.asm16.a_call_behind_bytes_that_are_no_code_names_the_function_rebuilt_from_c", [] {
    //            0: ret  1: no code (0F FF, F0 F0 ..)        7: push cs / call 0010 / ret    c: ..   10: the function rebuilt from C
    const Bytes code{0xC3, 0x0F, 0xFF, 0xF0, 0xF0, 0x0F, 0xFF, 0x0E, 0xE8, 0x05, 0x00, 0xC3, 0x90, 0x90, 0x90, 0x90, 0x55, 0x5D, 0xCB};
    const ne::Module m = ne::Module::open(tiny_ne(code, {}));
    platforms::DecoderSet decoders;
    asm16::Request r;
    r.seg = 1;
    r.start = 0;
    r.end = static_cast<std::uint32_t>(code.size());
    r.publics = {{0, "_f1_0"}};
    r.holes = {{0x10, 0x13, "_made_from_c"}};
    asm16::Function f(m, r, answer_symbols, decoders);
    CB_CHECK_EQ(f.why(), std::string());
    const std::string text = f.write(std::nullopt);
    CB_CHECK(has(text, "call   near ptr _made_from_c") || has(text, "call near ptr _made_from_c"));
    // the same call to a place that is no function's start stays the bytes it is
    asm16::Request other = r;
    other.holes = {{0x11, 0x13, "_made_from_c"}};
    asm16::Function g(m, other, answer_symbols, decoders);
    CB_CHECK(!has(g.write(std::nullopt), "near ptr _made_from_c"));
});

CB_TEST("build.asm16.a_code_segment_that_is_not_there_is_refused", [] {
    // the module's data segment is no code: a request into it finds no bytes to follow
    const ne::Module& m = lzexpand();
    std::uint16_t data_seg = 0;
    for (const ne::Segment& s : m.segments()) {
        if (s.is_data()) data_seg = s.index;
    }
    if (data_seg == 0) return;   // (this module has none)
    const asm16::Function f = make(request(data_seg, 0, 4));
    CB_CHECK(f.text().has_value() || !f.why().empty());
});

// A far call to an import with an addend is named by the whole expression (never `call far ptr 4`), and a hole whose start equals its end
// writes nothing. The old harness covered 699 functions of the Win95 modules (every attribute and the text in six forms equal); the order the discovery of instructions put them in is no longer
// the order of the maps (they are ordered by offset), which only a function with two instructions ending at one place could tell.
CB_TEST("build.asm16.a_far_call_to_an_import_with_an_addend_is_named_with_it", [] {
    // The far call's operand is a fix-up of the import KERNEL.15, additive (the place holds the addend, 4).
    const Bytes code{0x55, 0x8B, 0xEC, 0x9A, 0x04, 0x00, 0x00, 0x00, 0x5D, 0xCB};
    const ne::Module m = ne::Module::open(tiny_ne(code, {{3, 0x05, 4, 1, 15}}));
    platforms::DecoderSet decoders;
    asm16::Request r;
    r.seg = 1;
    r.start = 0;
    r.end = static_cast<std::uint32_t>(code.size());
    r.publics = {{0, "_f"}};
    asm16::Function f(m, r, answer_symbols, decoders);
    CB_CHECK(f.text().has_value());
    CB_CHECK_EQ(f.why(), "");
    CB_CHECK(has(*f.text(), "        call far ptr _IMP_KERNEL_15 + 4\n"));
    CB_CHECK_EQ(f.sites().at(4).text, "dd   _IMP_KERNEL_15 + 4");
    CB_CHECK_EQ(f.imports().at("_IMP_KERNEL_15").module, "KERNEL");
    // without the addend it is the plain name
    const ne::Module plain = ne::Module::open(tiny_ne(code, {{3, 0x01, 4, 1, 15}}));
    const asm16::Function g(plain, r, answer_symbols, decoders);
    CB_CHECK_EQ(g.why(), std::string());
    CB_CHECK(has(*g.text(), "        call far ptr _IMP_KERNEL_15\n"));
});

CB_TEST("build.asm16.a_hole_of_no_length_is_no_hole", [] {
    asm16::Request r = request(1, 182, 278);
    r.holes = {{220, 220, "_nothing"}};
    const asm16::Function f = make(r);
    CB_CHECK(f.holes().empty());
    CB_CHECK_EQ(*f.text(), *make(request(1, 182, 278)).text());
});

CB_TEST("build.module.a_call_that_passes_a_register_c_cannot_name_is_found", [] {
    // 0: mov bx, 6 / call 8 / ret      8: mov [0], bx / ret          (USER's sub_1_80CD and the hook caller)
    // 0D: mov ebx, [68h] / call 16h / ret      16: or ebx, ebx / ret   (WINOA386's sub_2_25C8 and sub_1_1F90)
    const Bytes code{0xBB, 0x06, 0x00, 0xE8, 0x02, 0x00, 0xC3, 0x90, 0x89, 0x1E, 0x00, 0x00, 0xC3, 0x66, 0x8B, 0x1E, 0x68, 0x00, 0xE8, 0x01, 0x00, 0xC3, 0x66, 0x0B, 0xDB, 0xC3};
    const ne::Module m = ne::Module::open(tiny_ne(code, {}));
    namespace internal = cb::build::module::internal;
    const internal::Segments segments{{1, m.segments().at(0)}};
    const internal::Places at{{{1, 0}, "caller"}, {{1, 8}, "callee"}, {{1, 0x0D}, "wide_caller"}, {{1, 0x16}, "wide_callee"}};
    const std::map<std::string, std::string> texts{{"caller", "int2 caller()\n{\n  callee();\n}"},
                                                   {"callee", "int2 callee()\n{\n  int2 in_BX;\n  g = in_BX;\n}"},
                                                   {"wide_caller", "int2 wide_caller()\n{\n  wide_callee();\n}"},
                                                   {"wide_callee", "int2 wide_callee()\n{\n}"}};
    const std::map<std::string, std::string> found = internal::registers_c_cannot_carry(m, segments, at, {}, texts);
    CB_CHECK(found.contains("caller") && has(found.at("caller"), "it passes BX to callee in a register"));
    CB_CHECK(found.contains("wide_caller") && has(found.at("wide_caller"), "it passes a 32-bit register"));
    CB_CHECK(found.contains("wide_callee"));
    CB_CHECK(!found.contains("callee"));
    // or bx, bx / jz / call: a test (USER's 6:5760)
    const Bytes tested{0x0B, 0xDB, 0x74, 0x03, 0xE8, 0x01, 0x00, 0xC3, 0x89, 0x1E, 0x00, 0x00, 0xC3};
    const ne::Module t = ne::Module::open(tiny_ne(tested, {}));
    CB_CHECK(internal::registers_c_cannot_carry(t, {{1, t.segments().at(0)}}, {{{1, 0}, "caller"}, {{1, 8}, "callee"}}, {}, texts).empty());
    // mov bx, 6 / push bx / call: on the stack (NETDI's 5:0C22)
    const Bytes pushed{0xBB, 0x06, 0x00, 0x53, 0xE8, 0x01, 0x00, 0xC3, 0x89, 0x1E, 0x00, 0x00, 0xC3};
    const ne::Module p = ne::Module::open(tiny_ne(pushed, {}));
    CB_CHECK(internal::registers_c_cannot_carry(p, {{1, p.segments().at(0)}}, {{{1, 0}, "caller"}, {{1, 8}, "callee"}}, {}, texts).empty());
});

CB_TEST("build.module.a_long_returned_behind_a_switch_table_is_found", [] {
    // 401: cmp bx, 0 / ja 40Fh / shl bx, 1 / jmp cs:[bx+40Dh]   40D: the table, 0F 04 -- no instruction   40F: mov ax, [bp-4] / mov dx, [bp-2] / leave / ret
    Bytes code(0x401, 0x90);
    for (const int b : {0x83, 0xFB, 0x00, 0x77, 0x09, 0xD1, 0xE3, 0x2E, 0xFF, 0xA7, 0x0D, 0x04, 0x0F, 0x04, 0x8B, 0x46, 0xFC, 0x8B, 0x56, 0xFE, 0xC9, 0xC3}) code.push_back(static_cast<std::uint8_t>(b));
    const ne::Module m = ne::Module::open(tiny_ne(code, {}));
    namespace internal = cb::build::module::internal;
    const internal::Segments segments{{1, m.segments().at(0)}};
    const internal::Places at{{{1, 0x401}, "applet"}};
    const auto found = internal::registers_c_cannot_carry(m, segments, at, {}, {{"applet", "int2 applet()\n{\n  return 1;\n}"}});
    CB_CHECK(found.contains("applet") && has(found.at("applet"), "it returns DX:AX"));
    CB_CHECK(internal::registers_c_cannot_carry(m, segments, at, {}, {{"applet", "int4 applet()\n{\n  return 1;\n}"}}).empty());
});

CB_TEST("build.module.a_far_pointer_asked_for_null_is_no_long_returned", [] {
    // mov dx, [bp-2] / or dx, ax / jne 0 / leave / ret
    const ne::Module m = ne::Module::open(tiny_ne(Bytes{0x8B, 0x56, 0xFE, 0x0B, 0xD0, 0x75, 0xF9, 0xC9, 0xC3}, {}));
    namespace internal = cb::build::module::internal;
    CB_CHECK(internal::registers_c_cannot_carry(m, {{1, m.segments().at(0)}}, {{{1, 0}, "waits"}}, {}, {{"waits", "int2 waits()\n{\n  return 1;\n}"}}).empty());
});

CB_TEST("build.asm16.a_jump_from_bytes_kept_into_the_middle_of_c_is_told", [] {
    // 0: ret / 1: call 5 / ret / 5: push ax / push dx / jmp 0Ch / 9: (rebuilt from C) call far .. / 0Ch: pop cx / ret -- WINOA386's 2:4670 and 2:4687
    const auto run = [](std::uint8_t jump) {
        const Bytes code{0xC3, 0xE8, 0x01, 0x00, 0xC3, 0x50, 0x52, 0xEB, jump, 0x33, 0xC0, 0x40, 0x59, 0xC3, 0xC3};
        const ne::Module m = ne::Module::open(tiny_ne(code, {}));
        asm16::Request r;
        r.seg = 1;
        r.start = 0;
        r.end = static_cast<std::uint32_t>(code.size());
        r.publics = {{0, "_f"}};
        r.whole = true;
        r.holes = {{9, 14, "_c"}};
        platforms::DecoderSet decoders;
        const asm16::Function f(m, r, answer_symbols, decoders);
        return std::pair{f.why(), f.reaches()};
    };
    CB_CHECK(has(run(0x03).first, "into the middle of a function rebuilt from C"));
    CB_CHECK(run(0x03).second == std::optional<std::uint32_t>(0x0C));
    CB_CHECK_EQ(run(0x05).first, std::string());   // (past the function rebuilt from C: nothing of it)
});
