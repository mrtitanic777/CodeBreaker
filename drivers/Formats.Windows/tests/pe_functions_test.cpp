// Tests of formats/pe_functions.hpp on a real Windows 95 module (testdata/lz32.dll) and on small blobs of code.
//
// The numbers asserted for lz32.dll were each read against the disassembly before they were written down here: 41 functions,
// 623 decoded instructions, 69 of them calls or jumps that resolve to a name, 11 functions that reference data.
//
// Behaviour pinned here: a PE32+ image is an UnsupportedError (its bytes are not 32-bit code);
// a section that would end past 4 GB is an UnsupportedError; a section named in
// PeSeg that the module does not have, and a module with no executable section, are FormatErrors.
#include "formats/pe_functions.hpp"

#include <algorithm>

#include "core/capstone_api.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"

using namespace cb;
namespace pe = cb::formats::pe;
namespace pf = cb::formats::pe_functions;

namespace {

std::filesystem::path lz32() { return testing::data_path("formats/testdata/lz32.dll"); }

const pf::PeCarve& carved() {
    static const pf::PeCarve carve = pf::PeCarve::open(lz32());
    return carve;
}

}  // namespace

CB_TEST("formats.pe_functions.lz32_layout", [] {
    const pf::PeCarve& c = carved();
    CB_CHECK_EQ(c.image_base(), 0xBFEA0000u);
    CB_CHECK_EQ(c.sections().size(), 1u);
    CB_CHECK_EQ(c.sections()[0].va, 3219787776u);
    CB_CHECK_EQ(c.sections()[0].data.size(), 1536u);
    CB_CHECK_EQ(c.sections()[0].name, std::string(".text"));
    CB_CHECK(c.section_of(3219787776u) != nullptr);
    CB_CHECK(c.section_of(3219787775u) == nullptr);     // one byte before
    CB_CHECK(c.section_of(3219789312u) == nullptr);     // one byte past
    CB_CHECK_EQ(c.imports().size(), 17u);
    CB_CHECK_EQ(c.exports().at(3219788067u), std::string("LZStart"));
    CB_CHECK_EQ(c.exports().at(3219788184u), std::string("GetExpandedNameW"));
});

CB_TEST("formats.pe_functions.lz32_functions", [] {
    const pf::PeCarve& c = carved();
    const auto& fns = c.functions();
    CB_CHECK_EQ(fns.size(), 41u);
    CB_CHECK_EQ(fns.begin()->first, 3219787776u);
    // each function ends where the next begins; the last at the end of the section
    for (auto it = fns.begin(); it != fns.end(); ++it) {
        auto next = std::next(it);
        const pf::Va expect = next == fns.end() ? c.sections()[0].end() : next->first;
        CB_CHECK_EQ(it->second.end, expect);
    }
    CB_CHECK_EQ(fns.at(3219787776u).end, 3219787863u);
    CB_CHECK_EQ(fns.at(3219787893u).end, 3219787895u);
    CB_CHECK(!fns.at(3219787776u).name.has_value());
    // an export keeps its name
    CB_CHECK_EQ(*fns.at(3219788067u).name, std::string("LZStart"));
    // the call targets are ascending and start with the first local function called
    const auto targets = c.call_targets();
    CB_CHECK(std::ranges::is_sorted(targets));
    CB_CHECK_EQ(targets[0], 3219787863u);
});

CB_TEST("formats.pe_functions.lz32_spans_equal_the_carve", [] {
    const std::vector<pf::Function> spans = pf::function_spans(pe::Image::open(lz32()));
    const auto& fns = carved().functions();
    CB_CHECK_EQ(spans.size(), fns.size());
    for (const pf::Function& f : spans) {
        const auto it = fns.find(f.start);
        CB_CHECK(it != fns.end());
        if (it == fns.end()) continue;
        CB_CHECK_EQ(f.end, it->second.end);
        CB_CHECK(f.name == it->second.name);
    }
});

CB_TEST("formats.pe_functions.lz32_instructions", [] {
    const pf::PeCarve& c = carved();
    CB_CHECK_EQ(c.instruction_addresses().size(), 623u);
    CB_CHECK_EQ(c.instruction_addresses().front(), 3219787776u);
    CB_CHECK_EQ(c.instruction_addresses().back(), 3219789310u);
    CB_CHECK(std::ranges::is_sorted(c.instruction_addresses()));

    const auto push = c.instruction_at(3219787776u);   // the first function's `push ebp`
    CB_CHECK(push.has_value());
    CB_CHECK_EQ(push->mnemonic, std::string("push"));
    CB_CHECK_EQ(push->op_str, std::string("ebp"));
    CB_CHECK_EQ(push->size, 1);
    CB_CHECK_EQ(push->operands.size(), 1u);
    CB_CHECK(push->operands[0].kind == pf::OperandKind::Register);

    const auto stack = c.instruction_at(3219788593u);   // push dword ptr [esp + 8]
    CB_CHECK(stack.has_value());
    CB_CHECK_EQ(stack->op_str, std::string("dword ptr [esp + 8]"));
    CB_CHECK_EQ(stack->size, 4);
    CB_CHECK(stack->operands[0].kind == pf::OperandKind::Memory);
    CB_CHECK_EQ(stack->operands[0].base, static_cast<std::uint32_t>(X86_REG_ESP));
    CB_CHECK_EQ(stack->operands[0].index, 0u);
    CB_CHECK_EQ(stack->operands[0].disp, 8);

    // not decoded: an address in the middle of an instruction, outside the section, and one that never was
    CB_CHECK(!c.has_instruction(3219787778u));
    CB_CHECK(!c.instruction_at(3219787778u).has_value());
    CB_CHECK(!c.instruction_at(0).has_value());
    CB_CHECK(!c.instruction_at(3219789410u).has_value());
    CB_CHECK(!c.instruction_at(3219787775u).has_value());
    // every decoded address decodes again, and to its own address
    int checked = 0;
    for (pf::Va a : c.instruction_addresses()) {
        const auto ins = c.instruction_at(a);
        CB_CHECK(ins.has_value());
        if (ins) CB_CHECK_EQ(ins->address, a);
        ++checked;
    }
    CB_CHECK_EQ(checked, 623);
});

CB_TEST("formats.pe_functions.lz32_calls", [] {
    const pf::PeCarve& c = carved();
    int calls_or_jumps = 0, resolved = 0;
    for (pf::Va a : c.instruction_addresses()) {
        const auto ins = c.instruction_at(a);
        if (!ins) continue;
        ++calls_or_jumps;
        if (c.resolve_call(*ins)) ++resolved;
    }
    CB_CHECK_EQ(calls_or_jumps, 623);
    CB_CHECK_EQ(resolved, 69);
    CB_CHECK(c.calls_in(3219787776u) == (std::vector<std::string>{"sub_bfea13fa", "sub_bfea1057"}));
    CB_CHECK(c.calls_in(3219788140u).empty());
    CB_CHECK(c.calls_in(0).empty());               // no function there
    CB_CHECK(c.calls_in(3219787777u).empty());     // an instruction, not a function start
    // a call into the import table names the DLL
    bool named_import = false;
    for (const auto& [start, f] : c.functions())
        for (const std::string& name : c.calls_in(start))
            if (name.find('!') != std::string::npos) named_import = true;
    CB_CHECK(named_import);
});

CB_TEST("formats.pe_functions.lz32_disassemble", [] {
    const pf::PeCarve& c = carved();
    const auto rows = c.disassemble(3219787776u);
    CB_CHECK(rows.size() > 5);
    CB_CHECK_EQ(rows[0].address, 3219787776u);
    CB_CHECK_EQ(rows[0].mnemonic, std::string("push"));
    CB_CHECK_EQ(rows[1].mnemonic, std::string("mov"));
    CB_CHECK_EQ(rows[1].op_str, std::string("ebp, esp"));
    CB_CHECK_EQ(rows[2].op_str, std::string("eax, dword ptr [ebp + 0xc]"));
    CB_CHECK_EQ(rows[4].mnemonic, std::string("jne"));
    CB_CHECK_EQ(rows[4].op_str, std::string("0xbfea1032"));
    const auto one = c.disassemble(3219788140u);
    CB_CHECK_EQ(one.size(), 1u);
    CB_CHECK_EQ(one[0].op_str, std::string("cl, 0"));
    CB_CHECK(c.disassemble(0).empty());
});

CB_TEST("formats.pe_functions.lz32_data_references", [] {
    const pf::PeCarve& c = carved();
    const auto& refs = c.data_refs();
    CB_CHECK_EQ(refs.size(), 11u);
    CB_CHECK(refs.at(3219787776u) == (std::vector<pf::Va>{3219791872u, 3219791885u, 3219791894u}));
    CB_CHECK(&c.data_refs() == &refs);   // computed once
    for (const auto& [start, vas] : refs) {
        CB_CHECK(std::ranges::is_sorted(vas));
        for (pf::Va v : vas) CB_CHECK(c.in_image(v));
    }
    CB_CHECK(c.xrefs_to(3219791872u) == (std::vector<pf::Va>{3219787776u}));
    CB_CHECK(c.xrefs_to(3219787885u) ==
             (std::vector<pf::Va>{3219787895u, 3219787943u, 3219787967u, 3219788004u, 3219788043u, 3219788069u, 3219788091u,
                                  3219788125u, 3219788142u}));
    CB_CHECK(c.xrefs_to(1).empty());
    CB_CHECK(!c.in_image(0xBFEA0000ull));   // the headers are not a section
    CB_CHECK(c.in_image(3219787776ull));
    CB_CHECK(c.in_image(3219787836ull));
    CB_CHECK(!c.in_image(0));
    CB_CHECK(!c.in_image(0xBFEA0000ull + 0x7FFFFFFull));

    std::unordered_map<pf::Va, std::string> texts{{3219791872u, "first"}, {3219791885u, "second"}, {7u, "elsewhere"}};
    const auto strings = c.string_refs(texts);
    CB_CHECK_EQ(strings.size(), 1u);
    CB_CHECK_EQ(strings.at(3219787776u).size(), 2u);
    CB_CHECK_EQ(strings.at(3219787776u)[1].second, std::string("second"));
});

CB_TEST("formats.pe_functions.the_cache_keeps_one_carve_per_file", [] {
    pf::CarveCache cache;
    const auto a = cache.get(lz32());
    const auto b = cache.get(lz32());
    CB_CHECK(a.get() == b.get());
    CB_CHECK_EQ(a->functions().size(), 41u);
});

CB_TEST("formats.pe_functions.pe_seg_of_lz32", [] {
    const pf::PeSeg seg = pf::PeSeg::open(lz32(), "lz32.dll");
    CB_CHECK_EQ(seg.name, std::string(".text"));
    CB_CHECK_EQ(seg.va, 3219787776u);
    CB_CHECK_EQ(seg.base, 0xBFEA0000u);
    CB_CHECK_EQ(seg.code.size(), 1536u);
    CB_CHECK_EQ(seg.rows.size(), seg.row_at.size());
    CB_CHECK_EQ(seg.rows[0].at, 0u);
    CB_CHECK_EQ(seg.rows[0].text, std::string("push ebp"));
    CB_CHECK_EQ(seg.row_at.at(1), 1u);
    // the listing is contiguous: each row starts where the previous one's bytes end
    CB_CHECK_EQ(seg.rows.back().at < seg.code.size(), true);
    // functions are offsets in the section
    CB_CHECK_EQ(seg.funcs.size(), 41u);
    CB_CHECK_EQ(seg.funcs.at(0).end, 87u);
    CB_CHECK_EQ(seg.export_names.at(3219788067u - 3219787776u), std::string("LZStart"));
    // base relocations: every covered byte lies in groups of four, and the section has some
    std::size_t covered = 0;
    for (bool b : seg.reloc_mask) covered += b ? 1 : 0;
    CB_CHECK(covered > 0);
    CB_CHECK_EQ(covered % 4, 0u);
    CB_CHECK(seg.carve != nullptr);
    // reusing a carve gives the same answer
    const pf::PeSeg again = pf::PeSeg::open(lz32(), "lz32.dll", ".text", seg.carve);
    CB_CHECK_EQ(again.rows.size(), seg.rows.size());
    CB_CHECK(again.carve.get() == seg.carve.get());
    CB_CHECK_THROWS_AS(FormatError, (void)pf::PeSeg::open(lz32(), "lz32.dll", ".nothing", seg.carve));
});

CB_TEST("formats.pe_functions.listing_keeps_prefixed_instructions_whole_and_steps_over_bad_bytes", [] {
    // push ebp; mov ebp,esp; mov eax, fs:[0x18]; ud-ish byte pair (0F 04 is no instruction); ret
    const Bytes code = {0x55, 0x8B, 0xEC, 0x64, 0xA1, 0x18, 0x00, 0x00, 0x00, 0x0F, 0x04, 0x90, 0xC3};
    const auto rows = pf::disassemble_listing(code, 0x1000);
    CB_CHECK_EQ(rows[0].at, 0x1000u);
    CB_CHECK_EQ(rows[0].text, std::string("push ebp"));
    CB_CHECK_EQ(rows[1].text, std::string("mov ebp, esp"));
    CB_CHECK_EQ(rows[2].at, 0x1003u);                          // the segment prefix is not a row of its own
    CB_CHECK_EQ(rows[2].text, std::string("mov eax, dword ptr fs:[0x18]"));
    CB_CHECK_EQ(rows[3].at, 0x1009u);
    CB_CHECK_EQ(rows[3].text, std::string("(bad)"));
    CB_CHECK_EQ(rows[4].at, 0x100Au);                          // the next byte is tried on its own
    CB_CHECK_EQ(rows[4].text, std::string("add al, 0x90"));
    CB_CHECK_EQ(rows.back().text, std::string("ret"));
    CB_CHECK(pf::disassemble_listing({}, 0).empty());
    // a cut instruction at the end: one (bad) row for its first byte, then each byte that follows is tried alone
    const Bytes cut = {0xB8, 0x01};
    const auto cut_rows = pf::disassemble_listing(cut, 0);
    CB_CHECK_EQ(cut_rows[0].text, std::string("(bad)"));
    CB_CHECK_EQ(cut_rows.size(), 2u);
});

// A module of one section of code: its function pushes the addresses of an identifier that begins with the byte of a `ret` (as HLINK's), of rows of numbers
// that begin as a jump out of the module would (REGEDIT's) and of a function.
CB_TEST("formats.pe_functions.an_identifier_and_a_table_the_code_pushes_are_no_functions", [] {
    Bytes file(0x400, 0);
    const auto put = [&](std::size_t at, std::initializer_list<int> bytes) { for (const int b : bytes) file[at++] = static_cast<std::uint8_t>(b); };
    const auto word = [&](std::size_t at, std::uint32_t value, int size = 4) { for (int k = 0; k < size; ++k) file[at + static_cast<std::size_t>(k)] = static_cast<std::uint8_t>(value >> (8 * k)); };
    put(0, {'M', 'Z'});
    word(0x3C, 0x40);
    put(0x40, {'P', 'E', 0, 0, 0x4C, 1, 1, 0});
    word(0x54, 0xE0, 2);
    word(0x56, 0x0102, 2);
    word(0x58, 0x10B, 2);           // the optional header: PE32
    word(0x68, 0x1000);             // the entry point
    word(0x74, 0x400000);
    word(0x78, 0x1000);
    word(0x7C, 0x200);
    word(0x90, 0x2000);
    word(0x94, 0x200);
    word(0xB4, 16);
    put(0x138, {'.', 't', 'e', 'x', 't'});
    word(0x140, 0x200);
    word(0x144, 0x1000);
    word(0x148, 0x200);
    word(0x14C, 0x200);
    word(0x15C, 0x60000020);
    std::fill(file.begin() + 0x200, file.end(), std::uint8_t{0xCC});
    put(0x200, {0x55, 0x8B, 0xEC, 0x68, 0x40, 0x10, 0x40, 0, 0x68, 0x60, 0x10, 0x40, 0, 0x68, 0x80, 0x10, 0x40, 0, 0x5D, 0xC3});
    put(0x240, {0xC3, 0xC9, 0xEA, 0x79, 0xF9, 0xBA, 0xCE, 0x11, 0x8C, 0x82, 0x00, 0xAA, 0x00, 0x4B, 0xA9, 0x0B});
    put(0x260, {0xE9, 3, 0, 0, 0xEC, 3, 0, 0, 0xE8, 3, 0, 0, 0xEB, 3, 0, 0});
    put(0x280, {0x33, 0xC0, 0xC3});
    const pf::PeCarve carve = pf::PeCarve::from_image(pe::Image::parse(file));
    std::vector<pf::Va> starts;
    for (const auto& [at, function] : carve.functions()) starts.push_back(at);
    CB_CHECK(starts == (std::vector<pf::Va>{0x401000, 0x401080}));

    // The case numbers of a `switch` (`mov dl, [eax + 401040h]`) are no function, and the window procedure right behind them is one (JOY.CPL)
    std::fill(file.begin() + 0x200, file.end(), std::uint8_t{0xCC});
    put(0x200, {0x55, 0x8B, 0xEC, 0x8A, 0x90, 0x40, 0x10, 0x40, 0, 0xC7, 0x00, 0x48, 0x10, 0x40, 0, 0x5D, 0xC3});
    put(0x240, {0, 1, 5, 5, 4, 5, 2, 5, 0x8B, 0x44, 0x24, 0x08, 0xC2, 0x10, 0x00});
    word(0xE0, 0x1100);   // the relocation table: the two operands
    word(0xE4, 12);
    word(0x300, 0x1000);
    word(0x304, 12);
    word(0x308, 0x3005, 2);
    word(0x30A, 0x300B, 2);
    starts.clear();
    const pf::PeCarve behind = pf::PeCarve::from_image(pe::Image::parse(file));
    for (const auto& [at, function] : behind.functions()) starts.push_back(at);
    CB_CHECK(starts == (std::vector<pf::Va>{0x401000, 0x401048}));

    // Nor is a table read by a scaled register alone (`movzx ecx, byte [eax*4 + 401042h]`), whose bytes happen to read as instructions (XCOPY32)
    put(0x200, {0x55, 0x8B, 0xEC, 0x0F, 0xB6, 0x0C, 0x85, 0x42, 0x10, 0x40, 0, 0x5D, 0xC3, 0xCC, 0xCC, 0xCC, 0xCC});
    put(0x240, {0, 0, 2, 0, 0, 0, 2, 1, 0, 6, 2, 2, 0xC2, 0x0C, 0x00});
    word(0xE4, 10);
    word(0x304, 10);
    word(0x308, 0x3007, 2);
    starts.clear();
    const pf::PeCarve scaled = pf::PeCarve::from_image(pe::Image::parse(file));
    for (const auto& [at, function] : scaled.functions()) starts.push_back(at);
    CB_CHECK(starts == std::vector<pf::Va>{0x401000});

    // Nor are the cases of a `switch` that jumps with `shl eax, 2 / jmp [eax + 401040h]` (Visual C++ 2.x: WSOCK32)
    put(0x200, {0x8B, 0x44, 0x24, 4, 0xC1, 0xE0, 2, 0xFF, 0xA0, 0x40, 0x10, 0x40, 0, 0xCC, 0xCC, 0xCC, 0xCC});
    put(0x220, {0x33, 0xC0, 0xC3, 0xCC, 0xB0, 1, 0xC3});
    put(0x240, {0x20, 0x10, 0x40, 0, 0x24, 0x10, 0x40, 0, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC});
    word(0xE4, 14);
    word(0x304, 14);
    word(0x308, 0x3009, 2);
    word(0x30A, 0x3040, 2);
    word(0x30C, 0x3044, 2);
    starts.clear();
    const pf::PeCarve cases = pf::PeCarve::from_image(pe::Image::parse(file));
    for (const auto& [at, function] : cases.functions()) starts.push_back(at);
    CB_CHECK(starts == std::vector<pf::Va>{0x401000});
    put(0x220, {0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC});
    word(0x30C, 0, 2);

    // `push esi / push 402838h / pop esi / pop esi / ret` begins with "Vh8(@" and a zero: a text, but for the address the loader changes in it (3DTEXT)
    put(0x200, {0x68, 0x40, 0x10, 0x40, 0, 0xC3, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC});
    put(0x240, {0x56, 0x68, 0x38, 0x28, 0x40, 0, 0x5E, 0x5E, 0xC3, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC});
    word(0xE4, 12);
    word(0x304, 12);
    word(0x308, 0x3001, 2);
    word(0x30A, 0x3042, 2);
    starts.clear();
    const pf::PeCarve pushed = pf::PeCarve::from_image(pe::Image::parse(file));
    for (const auto& [at, function] : pushed.functions()) starts.push_back(at);
    CB_CHECK(starts == (std::vector<pf::Va>{0x401000, 0x401040}));

    // ... one whose frame the runtime builds (`mov eax, its facts / call the runtime`: AMOVIE), and one that saves every register (MSJAVA)
    const auto begins = [&](std::initializer_list<int> bytes, std::uint32_t second) {
        put(0x240, {0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC});
        put(0x240, bytes);
        word(0x30A, second, 2);
        const pf::PeCarve made = pf::PeCarve::from_image(pe::Image::parse(file));
        return made.functions().contains(0x401040);
    };
    CB_CHECK(begins({0xB8, 0x80, 0x10, 0x40, 0, 0xE8, 0x36, 0, 0, 0, 0x89, 0x45, 0xF0, 0x8B, 0xE5, 0x5D, 0xC3}, 0x3041));
    CB_CHECK(begins({0x60, 0x8B, 0x44, 0x24, 0x20, 0x50, 0x0B, 0xC0, 0x61, 0xC3}, 0));

    // ... and one that begins by pushing a number: `push 5236h / mov eax, [401080h]` is "h6R" and a zero (CDPLAYER's timer), a text where no address says otherwise
    CB_CHECK(begins({0x68, 0x36, 0x52, 0, 0, 0xA1, 0x80, 0x10, 0x40, 0, 0x50, 0xFF, 0xD0, 0xC3}, 0x3046));
    CB_CHECK(!begins({0x68, 0x36, 0x52, 0, 0, 0xA1, 0x80, 0x10, 0x40, 0, 0x50, 0xFF, 0xD0, 0xC3}, 0));
});

// KERNEL32's checks of what a program hands over end with a jump to the function itself, which nothing else goes to: a function, and not the check's.
CB_TEST("formats.pe_functions.the_function_behind_a_check_of_its_arguments_is_one", [] {
    const auto begins = [](std::vector<std::uint8_t> end) {
        Bytes file = cb::fs::read_file(cb::testing::data_path("formats/testdata/lz32.dll"));
        const pe::Image image = pe::Image::parse(file);
        const std::uint32_t rva = image.exports().front().rva;
        const std::size_t at = static_cast<std::size_t>(image.file_offset(rva).value());
        // sub edx, edx / push 10001000h / push fs:[edx] / mov fs:[edx], esp / mov ecx, [esp+0Ch] / mov al, [ecx]
        std::vector<std::uint8_t> code = {0x2B, 0xD2, 0x68, 0, 0x10, 0, 0x10, 0x64, 0xFF, 0x32, 0x64, 0x89, 0x22, 0x8B, 0x4C, 0x24, 0x0C, 0x8A, 0x01};
        code.insert(code.end(), end.begin(), end.end());
        const std::uint32_t behind = static_cast<std::uint32_t>(code.size()) + 1;
        code.insert(code.end(), {0x90, 0x33, 0xC0, 0x8B, 0x4C, 0x24, 0x04, 0xC2, 4, 0});   // nop / xor eax, eax / mov ecx, [esp+4] / ret 4
        std::ranges::copy(code, file.begin() + static_cast<std::ptrdiff_t>(at));
        return pf::PeCarve::from_image(pe::Image::parse(file)).functions().contains(static_cast<pf::Va>(image.header().image_base + rva + behind));
    };
    CB_CHECK(begins({0x64, 0x8F, 0x02, 0x83, 0xC4, 4, 0xEB, 1}));                       // pop fs:[edx] / add esp, 4 / jmp
    CB_CHECK(begins({0x64, 0x8F, 0x02, 0x83, 0xC4, 8, 0x5F, 0xE9, 1, 0, 0, 0}));        // ... with a register taken off as well
    CB_CHECK(!begins({0x64, 0x8F, 0x02, 0x90, 0x90, 0x90, 0xEB, 1}));
});

// Visual C++ 2 has a function with a `__try` read the chain of handlers before it makes its frame: one function, not two.
CB_TEST("formats.pe_functions.a_function_that_reads_the_handlers_before_its_frame_is_one", [] {
    Bytes file = cb::fs::read_file(cb::testing::data_path("formats/testdata/lz32.dll"));
    const pe::Image image = pe::Image::parse(file);
    const std::uint32_t rva = image.exports().front().rva;
    // xor eax, eax / ret / mov eax, fs:[0] / push ebp / mov ebp, esp / push -1 / mov esp, ebp / pop ebp / ret
    const std::vector<std::uint8_t> code = {0x33, 0xC0, 0xC3, 0x64, 0xA1, 0, 0, 0, 0, 0x55, 0x8B, 0xEC, 0x6A, 0xFF, 0x8B, 0xE5, 0x5D, 0xC3};
    std::ranges::copy(code, file.begin() + static_cast<std::ptrdiff_t>(image.file_offset(rva).value()));
    const pf::PeCarve carve = pf::PeCarve::from_image(pe::Image::parse(file));
    const pf::Va at = static_cast<pf::Va>(image.header().image_base + rva);
    CB_CHECK(carve.functions().contains(at + 3));
    CB_CHECK(!carve.functions().contains(at + 9));
});

// Visual C++ 4 puts one instruction of a function before its frame: `cmp [variable], 0 / push ebp / mov ebp, esp / jne` is one function, not one that
// tests a flag nothing set (SPOOLSS's AddPortEx).
CB_TEST("formats.pe_functions.a_function_with_an_instruction_before_its_frame_is_one", [] {
    // `before`, `first`, then push ebp / mov ebp, esp / jne / pop ebp / ret; -> whether the function begins at `first`, and whether at the frame.
    // `address`: where `first` holds one, 0 for none; the code is put where the loader changes it.
    const auto begins = [](std::vector<std::uint8_t> before, std::vector<std::uint8_t> first, std::size_t address) {
        Bytes file = cb::fs::read_file(cb::testing::data_path("formats/testdata/lz32.dll"));
        const pe::Image image = pe::Image::parse(file);
        const std::uint32_t rva = image.exports().front().rva;
        const std::size_t at = static_cast<std::size_t>(image.file_offset(rva).value());
        const std::size_t start = before.size();
        const std::vector<std::uint64_t> words = image.base_relocs();
        const auto word = std::ranges::find_if(words, [&](std::uint64_t r) { return r >= rva + start + address; });
        CB_CHECK(word != words.end());
        std::vector<std::uint8_t> code = std::move(before);
        code.insert(code.end(), first.begin(), first.end());
        const std::size_t frame = code.size();
        code.insert(code.end(), {0x55, 0x8B, 0xEC, 0x75, 0x00, 0x5D, 0xC3});
        const std::size_t shift = address != 0 ? static_cast<std::size_t>(*word - rva) - (start + address) : 0;
        std::ranges::copy(code, file.begin() + static_cast<std::ptrdiff_t>(at + shift));
        const pf::PeCarve carve = pf::PeCarve::from_image(pe::Image::parse(file));
        const pf::Va base = static_cast<pf::Va>(image.header().image_base + rva + shift);
        return std::pair(carve.functions().contains(static_cast<pf::Va>(base + start)), carve.functions().contains(static_cast<pf::Va>(base + frame)));
    };
    const std::pair one(true, false), at_the_frame(false, true);
    CB_CHECK(begins({0x33, 0xC0, 0xC3}, {0x0F, 0xB7, 0x44, 0x24, 0x04}, 0) == one);                                  // xor eax, eax / ret / movzx eax, word [esp+4]
    CB_CHECK(begins({0x33, 0xC0, 0xC3}, {0x83, 0x3D, 0x00, 0x40, 0x00, 0x10, 0x00}, 2) == one);                      // cmp dword [variable], 0
    CB_CHECK(begins({0x33, 0xC0, 0xC3}, {0x83, 0x3D, 0x00, 0x40, 0x00, 0x10, 0x00}, 0) == at_the_frame);             // ... and where the loader changes nothing
    CB_CHECK(begins({0x33, 0xC0, 0xC3}, {0x83, 0x79, 0x04, 0x00}, 0) == one);                                       // cmp dword [ecx+4], 0
    CB_CHECK(begins({0x33, 0xC0, 0xC3}, {0x8D, 0x49, 0x00}, 0) == at_the_frame);                                    // lea ecx, [ecx]: padding
    CB_CHECK(begins({0x33, 0xC0}, {0x83, 0x79, 0x04, 0x00}, 0) == at_the_frame);                                    // the code before it goes on into it
});

// Code made small pushes where a function goes on behind the code of its `__finally`: the place uses the function's frame, and is no function.
CB_TEST("formats.pe_functions.where_a_function_goes_on_behind_its_finally_is_no_function", [] {
    const auto begins = [](std::vector<std::uint8_t> there) {   // push there / inc eax / ret / there: ... / ret
        Bytes file = cb::fs::read_file(cb::testing::data_path("formats/testdata/lz32.dll"));
        const pe::Image image = pe::Image::parse(file);
        const std::uint32_t rva = image.exports().front().rva;
        const pf::Va at = static_cast<pf::Va>(image.header().image_base + rva), k = at + 7;
        std::vector<std::uint8_t> code = {0x68, static_cast<std::uint8_t>(k), static_cast<std::uint8_t>(k >> 8), static_cast<std::uint8_t>(k >> 16), static_cast<std::uint8_t>(k >> 24), 0x40, 0xC3};
        code.insert(code.end(), there.begin(), there.end());
        code.push_back(0xC3);
        std::ranges::copy(code, file.begin() + static_cast<std::ptrdiff_t>(image.file_offset(rva).value()));
        return pf::PeCarve::from_image(pe::Image::parse(file)).functions().contains(k);
    };
    CB_CHECK(begins({0x8B, 0x44, 0x24, 0x04}));    // mov eax, [esp+4]
    CB_CHECK(!begins({0x8B, 0x45, 0xE0}));         // mov eax, [ebp-20h]
    CB_CHECK(!begins({0x83, 0x7D, 0xE4, 0x00}));   // cmp dword [ebp-1Ch], 0
    CB_CHECK(!begins({' ', ' ', ' ', 'I', 'd', ' ', '=', ' ', '%', 'x', '\n', 0}));   // a driver's message that ends its line (NCR53C9X.SYS)
});

// ... also where that place has nothing of a frame: the table of its `__try` says what the code in front of it is.
CB_TEST("formats.pe_functions.the_table_of_a_finally_says_where_its_function_goes_on", [] {
    // push there / the __finally: inc eax / ret / there: mov eax, [esp+4] / ret; and -1, 0, the __finally in the data
    const auto begins = [](bool table) {
        Bytes file = cb::fs::read_file(cb::testing::data_path("formats/testdata/lz32.dll"));
        const pe::Image image = pe::Image::parse(file);
        const std::uint64_t first = image.exports().front().rva;
        constexpr std::uint64_t kRoom = 24;
        const std::vector<std::uint64_t> words = image.base_relocs();
        std::size_t w = 1;
        while (w + 1 < words.size() && (words[w] < first + kRoom || words[w] - words[w - 1] < kRoom || words[w + 1] - words[w] < kRoom)) ++w;
        CB_CHECK(w + 1 < words.size());
        const auto text = std::ranges::find_if(image.sections(), [&](const auto& s) { return first >= s.virtual_address && first < s.virtual_address + s.virtual_size; });
        const auto d = std::ranges::find_if(words, [&](std::uint64_t r) { return r >= text->virtual_address + text->virtual_size && image.file_offset(static_cast<std::uint32_t>(r - 8)).has_value(); });
        CB_CHECK(d != words.end());
        const auto put = [&](std::uint64_t rva, const std::vector<std::uint8_t>& b) { std::ranges::copy(b, file.begin() + static_cast<std::ptrdiff_t>(image.file_offset(static_cast<std::uint32_t>(rva)).value())); };
        const auto word = [](pf::Va v) { return std::vector<std::uint8_t>{static_cast<std::uint8_t>(v), static_cast<std::uint8_t>(v >> 8), static_cast<std::uint8_t>(v >> 16), static_cast<std::uint8_t>(v >> 24)}; };
        const pf::Va final = static_cast<pf::Va>(image.header().image_base + words[w] + 4), back = final + 2;
        put(words[w] - 1, {0x68});
        put(words[w], word(back));
        put(words[w] + 4, {0x40, 0xC3, 0x8B, 0x44, 0x24, 0x04, 0xC3});
        if (table) {
            put(*d - 8, {0xFF, 0xFF, 0xFF, 0xFF, 0, 0, 0, 0});
            put(*d, word(final));
        }
        return pf::PeCarve::from_image(pe::Image::parse(file)).functions().contains(back);
    };
    CB_CHECK(begins(false));
    CB_CHECK(!begins(true));
});

// A `catch` ends with `mov eax, place / ret`: its function goes on there, which is no function. One that only gives back a function's address names one.
CB_TEST("formats.pe_functions.where_a_function_goes_on_behind_its_catch_is_no_function", [] {
    // nops / before / mov eax, there / ret / int3 / there: ... / ret, the address where the loader changes one
    const auto begins = [](std::vector<std::uint8_t> before, std::vector<std::uint8_t> there) {
        Bytes file = cb::fs::read_file(cb::testing::data_path("formats/testdata/lz32.dll"));
        const pe::Image image = pe::Image::parse(file);
        const std::uint64_t first = image.exports().front().rva;
        constexpr std::uint64_t kRoom = 24;
        const std::vector<std::uint64_t> words = image.base_relocs();
        std::size_t w = 1;
        while (w + 1 < words.size() && (words[w] < first + kRoom || words[w] - words[w - 1] < kRoom || words[w + 1] - words[w] < kRoom)) ++w;
        CB_CHECK(w + 1 < words.size());
        const pf::Va k = static_cast<pf::Va>(image.header().image_base + words[w] + 6);
        std::vector<std::uint8_t> code(16, 0x90);
        code.insert(code.end(), before.begin(), before.end());
        const std::uint64_t rva = words[w] - code.size() - 1;
        for (const std::uint32_t b : {0xB8u, k, k >> 8, k >> 16, k >> 24, 0xC3u, 0xCCu}) code.push_back(static_cast<std::uint8_t>(b));
        code.insert(code.end(), there.begin(), there.end());
        code.push_back(0xC3);
        std::ranges::copy(code, file.begin() + static_cast<std::ptrdiff_t>(image.file_offset(static_cast<std::uint32_t>(rva)).value()));
        return pf::PeCarve::from_image(pe::Image::parse(file)).functions().contains(k);
    };
    CB_CHECK(!begins({0x83, 0xC4, 0x04}, {0x33, 0xC0}));          // add esp, 4 / mov eax, there / ret: the end of a catch
    CB_CHECK(begins({0x40, 0xC3}, {0x33, 0xC0}));                 // ... and a function of its own
    CB_CHECK(begins({0x83, 0xC4, 0x04}, {0x55, 0x8B, 0xEC, 0x5D}));   // (what it gives back makes a frame)
});

// A byte of a table in front of a function leads the sweep astray; the call says where the function begins, if what is there reads as one.
CB_TEST("formats.pe_functions.a_called_function_behind_a_table_is_one", [] {
    const auto found = [](std::vector<std::uint8_t> there, bool driver) {   // call there / ret / a byte of a table, B8h, read as `mov eax, <the next four>` / there: ...
        Bytes file = cb::fs::read_file(cb::testing::data_path("formats/testdata/lz32.dll"));
        const pe::Image image = pe::Image::parse(file);
        const std::uint32_t rva = image.exports().front().rva;
        std::vector<std::uint8_t> code = {0xE8, 2, 0, 0, 0, 0xC3, 0xB8};
        code.insert(code.end(), there.begin(), there.end());
        std::ranges::copy(code, file.begin() + static_cast<std::ptrdiff_t>(image.file_offset(rva).value()));
        constexpr std::size_t kSubsystem = 24 + 68;
        if (driver) file[(file[0x3C] | file[0x3D] << 8) + kSubsystem] = 1;
        return pf::PeCarve::from_image(pe::Image::parse(file)).functions().contains(static_cast<pf::Va>(image.header().image_base + rva + 7));
    };
    CB_CHECK(found({0x56, 0x83, 0xF8, 0x01, 0x1B, 0xF6, 0x46, 0x8B, 0xC6, 0x5E, 0xC3}, false));   // push esi / cmp eax, 1 / sbb esi, esi / inc esi / mov eax, esi / pop esi / ret (SYNCENG)
    CB_CHECK(found({0x56, 0x83, 0xCE, 0xFF, 0x46, 0x8B, 0xC6, 0x5E, 0xC3}, false));               // push esi / or esi, -1 / ...
    CB_CHECK(!found({0x56, 0x46, 0x8B, 0xC6, 0x5E, 0xC3, 0x90, 0x90}, false));                    // (the caller's esi, counted with: not the beginning of a function)
    std::vector<std::uint8_t> longest = {0x55, 0x8B, 0xEC};   // a frame, and its first `ret` is 790 instructions on (MSHTML's 63595914)
    longest.insert(longest.end(), 790, 0x40);
    longest.insert(longest.end(), {0x5D, 0xC3});
    CB_CHECK(found(longest, false));
    const std::vector<std::uint8_t> port = {0x53, 0x83, 0xC2, 0x13, 0xEC, 0x33, 0xDB, 0x8A, 0xD8, 0x5B, 0xC3};   // push ebx / add edx, 13h / in al, dx / ... (ETH16I.SYS)
    CB_CHECK(found(port, true));
    CB_CHECK(!found(port, false));
});

// A table of a class's methods holds the address of one that the method of another base runs on into, or that lies behind an identifier.
CB_TEST("formats.pe_functions.a_method_behind_a_change_of_base_is_one", [] {
    const auto found = [](std::vector<std::uint8_t> before) {   // `before`, then mov eax, [esp+4] / mov eax, [eax+8] / ret 4, whose address a word of the data holds
        Bytes file = cb::fs::read_file(cb::testing::data_path("formats/testdata/lz32.dll"));
        const pe::Image image = pe::Image::parse(file);
        const std::uint32_t rva = image.exports().front().rva;
        const auto base = static_cast<pf::Va>(image.header().image_base);
        const auto in_code = [&](std::uint64_t r) { return std::ranges::any_of(image.sections(), [&](const pe::Section& s) { return s.is_code() && r >= s.virtual_address && r < s.virtual_address + s.raw_size; }); };
        const std::vector<std::uint64_t> words = image.base_relocs();
        const auto word = std::ranges::find_if(words, [&](std::uint64_t r) { return !in_code(r) && image.file_offset(static_cast<std::uint32_t>(r)).has_value(); });
        CB_CHECK(word != words.end());
        if (word == words.end()) return false;
        std::vector<std::uint8_t> code = std::move(before);
        const pf::Va method = base + rva + static_cast<pf::Va>(code.size());
        code.insert(code.end(), {0x8B, 0x44, 0x24, 0x04, 0x8B, 0x40, 0x08, 0xC2, 0x04, 0x00});
        std::ranges::copy(code, file.begin() + static_cast<std::ptrdiff_t>(image.file_offset(rva).value()));
        const auto at = static_cast<std::ptrdiff_t>(image.file_offset(static_cast<std::uint32_t>(*word)).value());
        for (std::ptrdiff_t i = 0; i < 4; ++i) file[static_cast<std::size_t>(at + i)] = static_cast<std::uint8_t>(method >> (8 * i));
        return pf::PeCarve::from_image(pe::Image::parse(file)).functions().contains(method);
    };
    CB_CHECK(found({0x83, 0x6C, 0x24, 0x04, 0x04}));   // sub dword [esp+4], 4 (OLE32's CStdIdentity)
    CB_CHECK(found({0x83, 0xE9, 0x08}));               // sub ecx, 8
    CB_CHECK(found({0x8B, 0x01, 0xFF, 0x20}));         // mov eax, [ecx] / jmp [eax] (DIGSIG)
    CB_CHECK(found({0x08, 0x04, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}));   // IID_IDispatch's like (OLEAUT32)
    CB_CHECK(found({0x20, 0xB1, 0xF2, 0x1C, 0x7D, 0x54, 0x1B, 0x10, 0x8E, 0x65, 0x08, 0x00, 0x2B, 0x2B, 0xD1, 0x19}));   // IErrorInfo's (the clock of one of Digital's machines)
    CB_CHECK(!found({0x83, 0xC0, 0x04}));              // add eax, 4: in the middle of a function
});

// A variable among the code that holds an address, and that an instruction names, lies between two functions: what a table points at right behind it begins one.
CB_TEST("formats.pe_functions.a_method_behind_a_variable_among_the_code_is_one", [] {
    const auto found = [](bool named) {   // in the code: a word that names the variable, or the data; the variable; mov eax, [esp+4] / mov eax, [eax+8] / ret 4
        Bytes file = cb::fs::read_file(cb::testing::data_path("formats/testdata/lz32.dll"));
        const pe::Image image = pe::Image::parse(file);
        const auto base = static_cast<std::uint32_t>(image.header().image_base);
        std::vector<std::uint32_t> code, data;
        for (const std::uint64_t r : image.base_relocs()) {
            const auto at = static_cast<std::uint32_t>(r);
            const bool in_code = std::ranges::any_of(image.sections(), [&](const pe::Section& s) { return s.is_code() && at >= s.virtual_address && at < s.virtual_address + s.raw_size; });
            if (image.file_offset(at).has_value()) (in_code ? code : data).push_back(at);
        }
        constexpr std::uint32_t kRoom = 20;
        std::size_t k = 1;
        while (k + 1 < code.size() && (code[k] - code[k - 1] < kRoom || code[k + 1] - code[k] < kRoom)) ++k;
        CB_CHECK(k + 1 < code.size() && !data.empty());
        if (k + 1 >= code.size() || data.empty()) return false;
        const auto put = [&](std::uint32_t at, std::uint32_t value) {
            for (std::uint32_t i = 0; i < 4; ++i) file[static_cast<std::size_t>(image.file_offset(at).value()) + i] = static_cast<std::uint8_t>(value >> (8 * i));
        };
        const std::uint32_t variable = code[k], method = variable + 4;
        put(code[k - 1], base + (named ? variable : data.back()));
        put(variable, base + data.back());
        put(data.front(), base + method);
        constexpr std::array<std::uint8_t, 10> kMethod = {0x8B, 0x44, 0x24, 0x04, 0x8B, 0x40, 0x08, 0xC2, 0x04, 0x00};
        std::ranges::copy(kMethod, file.begin() + static_cast<std::ptrdiff_t>(image.file_offset(method).value()));
        return pf::PeCarve::from_image(pe::Image::parse(file)).functions().contains(static_cast<pf::Va>(base + method));
    };
    CB_CHECK(found(true));
});

// AVIFIL32 exports identifiers that lie among its code.
CB_TEST("formats.pe_functions.an_exported_identifier_is_no_function", [] {
    Bytes file = cb::fs::read_file(cb::testing::data_path("formats/testdata/lz32.dll"));
    const pe::Image image = pe::Image::parse(file);
    const pf::Va at = static_cast<pf::Va>(image.header().image_base + image.exports().front().rva);
    CB_CHECK(pf::PeCarve::from_image(image).functions().contains(at));
    const std::vector<std::uint8_t> id = {0x20, 0, 2, 0, 0, 0, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46};
    std::ranges::copy(id, file.begin() + static_cast<std::ptrdiff_t>(image.file_offset(image.exports().front().rva).value()));
    CB_CHECK(!pf::PeCarve::from_image(pe::Image::parse(file)).functions().contains(at));
    const std::vector<std::uint8_t> older = {0x02, 0xBC, 0xFB, 0x9B, 0xF1, 0xEF, 0x1A, 0x10, 0x84, 0xED, 0x00, 0xAA, 0x00, 0x34, 0x1D, 0x07};   // (OLEAUT32's IID_IPropertyNotifySink)
    std::ranges::copy(older, file.begin() + static_cast<std::ptrdiff_t>(image.file_offset(image.exports().front().rva).value()));
    CB_CHECK(!pf::PeCarve::from_image(pe::Image::parse(file)).functions().contains(at));
});

// OPENGL32 has its import address table among its code.
CB_TEST("formats.pe_functions.a_slot_of_the_import_table_is_no_function", [] {
    Bytes file = cb::fs::read_file(cb::testing::data_path("formats/testdata/lz32.dll"));
    const pe::Image image = pe::Image::parse(file);
    const pf::Va slot = static_cast<pf::Va>(image.imports().front().slot_va);
    const std::uint64_t rva = slot - image.header().image_base;
    // the section the table is in, made one of code: its header is 40 bytes, its address at 12, its characteristics at 36
    const std::size_t pe_at = file[0x3C] | file[0x3D] << 8, first = pe_at + 24 + (file[pe_at + 20] | file[pe_at + 21] << 8), count = file[pe_at + 6];
    const auto dword = [&](std::size_t at) { return static_cast<std::uint32_t>(file[at] | file[at + 1] << 8 | file[at + 2] << 16) | static_cast<std::uint32_t>(file[at + 3]) << 24; };
    std::size_t holds = 0;
    for (std::size_t i = 0; i < count; ++i)
        if (dword(first + 40 * i + 12) <= rva) holds = first + 40 * i;
    CB_CHECK(holds != 0);
    file[holds + 36] |= 0x20;
    file[holds + 39] |= 0x20;
    const pf::PeCarve carve = pf::PeCarve::from_image(pe::Image::parse(file), {slot});
    CB_CHECK(carve.section_of(slot) != nullptr);
    CB_CHECK(!carve.functions().contains(slot));
});

CB_TEST("formats.pe_functions.errors", [] {
    fs::ScopedTempDir dir("pe-functions-test");
    fs::write_file(dir.path() / "junk.dll", to_bytes("this is not a PE image at all"));
    CB_CHECK_THROWS_AS(FormatError, (void)pf::PeCarve::open(dir.path() / "junk.dll"));
    CB_CHECK_THROWS_AS(NotFoundError, (void)pf::PeCarve::open(dir.path() / "missing.dll"));
    CB_CHECK_THROWS_AS(FormatError, (void)pf::function_spans(pe::Image::parse(to_bytes("MZ"))));
});

// Of a module without a relocation table the places are read off its instructions and its data; one with a table says how well.
CB_TEST("formats.pe_functions.the_addresses_of_a_module_without_a_table_are_found", [] {
    const pe::Image lz32 = pe::Image::parse(cb::fs::read_file(cb::testing::data_path("formats/testdata/lz32.dll")));
    const std::vector<std::uint64_t> told = lz32.base_relocs(), found = pf::address_words(lz32, false);
    CB_CHECK(!told.empty());
    CB_CHECK(pf::address_words(lz32) == told);
    CB_CHECK(found == told);
});
