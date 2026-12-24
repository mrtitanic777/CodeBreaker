// recompile/driver: a made-up title through the one recompiler, with a translator that writes each word's place and takes the calls
// it is handed. That Minecraft's and Up's files come out as XenonRecomp wrote them is docs/xbox360/recompiler.md's proof; this pins the
// driver's own part: the loaded image (the import records as the loader leaves them), the names (the entry is _xstart, a thunk its
// import's), the files.
#include "recompile/driver.hpp"

#include <filesystem>
#include <format>
#include <optional>
#include <string>

#include "base/config.hpp"
#include "core/error.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "recompile/import_names.hpp"

using namespace cb;
namespace dr = cb::recompile::driver;
namespace rcfg = cb::recompile::config;
namespace emt = cb::recompile::emit;

namespace {

constexpr std::uint32_t kDriverBase = 0x82000000;

void put_be(Bytes& b, std::uint32_t address, std::uint32_t w) {
    const std::size_t at = address - kDriverBase;
    b[at] = static_cast<std::uint8_t>(w >> 24);
    b[at + 1] = static_cast<std::uint8_t>(w >> 16);
    b[at + 2] = static_cast<std::uint8_t>(w >> 8);
    b[at + 3] = static_cast<std::uint8_t>(w);
}

// .text [+0, +0x100): the entry (in .pdata) calls the import's thunk at +0x40 and returns; a function at +0x10 that nothing names;
// .data at +0x1000 holds the import's slot; .pdata at +0x2000.
rcfg::Title made_title() {
    rcfg::Title t;
    t.base = kDriverBase;
    t.memory.assign(0x3000, 0);
    put_be(t.memory, kDriverBase, 0x48000041);                              // bl +0x40
    put_be(t.memory, kDriverBase + 4, 0x4E800020);                          // blr
    put_be(t.memory, kDriverBase + 0x10, 0x38600001);                       // li r3,1
    put_be(t.memory, kDriverBase + 0x14, 0x4E800020);                       // blr
    put_be(t.memory, kDriverBase + 0x40, 0x01000123);                       // the thunk's record, then mtctr r11; bctr
    put_be(t.memory, kDriverBase + 0x48, 0x7D6903A6);
    put_be(t.memory, kDriverBase + 0x4C, 0x4E800420);
    put_be(t.memory, kDriverBase + 0x1000, 0x00000123);                     // the slot
    put_be(t.memory, kDriverBase + 0x2000, kDriverBase);                    // .pdata: the entry, 8 bytes
    put_be(t.memory, kDriverBase + 0x2004, 0x00000200);
    const auto section = [&](std::string name, std::uint32_t offset, std::uint32_t size, std::uint32_t characteristics) {
        return recompile::discover::Image::Section{std::move(name), kDriverBase + offset, characteristics,
                                                   Bytes(t.memory.begin() + offset, t.memory.begin() + offset + size)};
    };
    t.image.sections = {section(".text", 0, 0x100, 0x60000020), section(".data", 0x1000, 0x10, 0xC0000040), section(".pdata", 0x2000, 0x10, 0x40000040)};
    t.image.code_begin = kDriverBase;
    t.image.code_end = kDriverBase + 0x100;
    t.image.code = t.image.sections[0].bytes;
    t.image.entry = kDriverBase;
    t.image.extents[kDriverBase] = 8;
    t.image.imports.insert(kDriverBase + 0x40);
    t.imports = {{kDriverBase + 0x1000, false, {}}, {kDriverBase + 0x40, true, recompile::import_symbol("xam.xex", 1)}};
    return t;
}

// Each word its own place as a comment; a bl is the call the writer hands back.
std::optional<emt::Translated> place_translator(std::uint32_t address, std::uint32_t word, std::uint32_t, const emt::Names& n) {
    if ((word >> 26) == 18 && (word & 1)) return emt::Translated{n.call(address + (word & 0x3FFFFFC))};
    return emt::Translated{std::format("\t// at {:X}\n", address)};
}

emt::Word plain_word(std::uint32_t, std::uint32_t word) {
    emt::Word w;
    w.word = word;
    w.decoded = word != 0xFFFFFFFF;
    w.mnemonic = "w";
    w.operands = std::format("{:08X}", word);
    w.ends_flow = word == 0x4E800020;
    return w;
}

const emt::File* file_named(const dr::Written& w, std::string_view name) {
    for (const emt::File& f : w.files) {
        if (f.name == name) return &f;
    }
    return nullptr;
}

}  // namespace

CB_TEST("recompile.driver.the_loaded_image_has_the_import_records_as_the_loader_leaves_them", [] {
    const recompile::discover::Memory m = dr::loaded_memory(made_title());
    CB_CHECK_EQ(m.word(kDriverBase + 0x40), 0x60000000u);   // the thunk: nop, nop, nop, blr
    CB_CHECK_EQ(m.word(kDriverBase + 0x48), 0x60000000u);
    CB_CHECK_EQ(m.word(kDriverBase + 0x4C), 0x4E800020u);
    CB_CHECK_EQ(m.word(kDriverBase + 0x1000), 0x23010000u);   // the slot's word, byte-reversed
    CB_CHECK_EQ(m.sections.size(), 3u);
    CB_CHECK(m.sections[0].code && !m.sections[1].code && !m.sections[2].code);
});

CB_TEST("recompile.driver.a_title_becomes_the_programs_files", [] {
    recompile::disassemble::Disassembler dis;
    dr::Options options;
    options.context_header = "// the context\n";
    const dr::Written w = dr::write_program(made_title(), dis, options, place_translator, plain_word);
    std::vector<std::string> names;
    for (const emt::File& f : w.files) names.push_back(f.name);
    CB_CHECK((names == std::vector<std::string>{"ppc_config.h", "ppc_context.h", "ppc_recomp_shared.h", "ppc_func_mapping.cpp", "ppc_recomp.0.cpp"}));
    CB_CHECK_EQ(w.functions, 2u);
    const emt::File* mapping = file_named(w, "ppc_func_mapping.cpp");
    CB_CHECK(mapping != nullptr);
    if (mapping == nullptr) return;
    CB_CHECK(mapping->text.find("\t{ 0x82000000, _xstart },\n\t{ 0x82000010, sub_82000010 },\n\t{ 0x82000040, __imp__NetDll_WSAStartup },\n") !=
             std::string::npos);
    const emt::File* code = file_named(w, "ppc_recomp.0.cpp");
    CB_CHECK(code != nullptr);
    if (code == nullptr) return;
    CB_CHECK(code->text.find("PPC_FUNC_IMPL(__imp___xstart) {\n\tPPC_FUNC_PROLOGUE();\n\t// w 48000041\n\t__imp__NetDll_WSAStartup(ctx, base);\n") !=
             std::string::npos);
    CB_CHECK(code->text.find("PPC_FUNC_IMPL(__imp__sub_82000010)") != std::string::npos);
    CB_CHECK(file_named(w, "ppc_context.h")->text == "#pragma once\n#include \"ppc_config.h\"\n\n// the context\n");
    CB_CHECK(file_named(w, "ppc_config.h")->text.find("#define PPC_IMAGE_SIZE 0x3000ull\n#define PPC_CODE_BASE 0x82000000ull\n#define PPC_CODE_SIZE 0x100ull\n") !=
             std::string::npos);
});

CB_TEST("recompile.driver.a_word_the_translator_declines_is_an_error", [] {
    recompile::disassemble::Disassembler dis;
    const auto declines = [](std::uint32_t, std::uint32_t word, std::uint32_t, const emt::Names&) -> std::optional<emt::Translated> {
        if (word == 0x38600001) return std::nullopt;
        return emt::Translated{"\t// x\n"};
    };
    bool threw = false;
    try {
        (void)dr::write_program(made_title(), dis, {}, declines, plain_word);
    } catch (const ToolError& e) {
        threw = std::string(e.what()).find("sub_82000010") != std::string::npos;
    }
    CB_CHECK(threw);
});

CB_TEST("recompile.import_names.xenias_tables_name_the_thunks", [] {
    CB_CHECK_EQ(recompile::import_symbol("xam.xex", 1), "__imp__NetDll_WSAStartup");
    CB_CHECK_EQ(recompile::import_symbol("xboxkrnl.exe", 3), "__imp__DbgPrint");
    CB_CHECK_EQ(recompile::import_symbol("xam.xex", 0xFFFF), "__imp__xam_Ordinal_65535");
    CB_CHECK_EQ(recompile::import_symbol("xbdm.xex", 7), "__imp__xbdm_Ordinal_7");
    CB_CHECK_EQ(recompile::import_symbol("", 7), "__imp__unknown_Ordinal_7");
});

CB_TEST("recompile.driver.the_comments_are_codebreakers_disassembler", [] {
    std::filesystem::path dir = config::current().checkout_root() / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (const auto env = env::path("CB_LANGUAGES_DIR")) dir = *env;
    const recompile::pcode_emit::Translator translator(dir / "ppc_64_xenonexact_be.sla");
    const dr::WordDecoder decode = dr::sleigh_words(translator);
    const emt::Word blr = decode(kDriverBase, 0x4E800020);
    CB_CHECK(blr.decoded && blr.mnemonic == "blr" && blr.ends_flow);
    CB_CHECK(decode(kDriverBase, 0x4E800420).ends_flow);                              // bctr
    CB_CHECK(decode(kDriverBase, 0x48000010).ends_flow);                              // b
    CB_CHECK(!decode(kDriverBase, 0x48000004).ends_flow);                             // b to the next instruction goes on there (xam 0x81722138)
    CB_CHECK(!decode(kDriverBase, 0x48000011).ends_flow);                             // bl goes on after the call
    CB_CHECK(!decode(kDriverBase, 0x4D820020).ends_flow);                             // beqlr goes on when not taken
    const emt::Word stwu = decode(kDriverBase, 0x9421FF40);
    CB_CHECK(stwu.decoded && stwu.mnemonic == "stwu" && stwu.operands == "r1,-0xc0(r1)");
    const emt::Word attn = decode(kDriverBase, 0x00008200);                           // POWER's attn: an instruction, as binutils read it
    CB_CHECK(attn.decoded && attn.mnemonic == "attn");
    const emt::Word data = decode(kDriverBase, 0x0000009C);
    CB_CHECK(!data.decoded && data.operands == ".long 0x0000009C");
});
