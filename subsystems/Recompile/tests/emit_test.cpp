// recompile/emit: the function writer, on a made-up function and a translator that writes each word's mnemonic and takes the
// ways out the writer hands it. That a title's files come out as XenonRecomp wrote them was proved when it replaced it (docs/xbox360/recompiler.md).
#include "recompile/emit.hpp"

#include <format>
#include <string>

#include "core/testing.hpp"

using namespace cb;
namespace em = cb::recompile::emit;

namespace {

em::Word word(std::uint32_t w, std::string mnemonic, bool ends_flow = false) {
    em::Word out;
    out.word = w;
    out.decoded = true;
    out.mnemonic = std::move(mnemonic);
    out.operands = "x";
    out.ends_flow = ends_flow;
    return out;
}

// A translator of the words below: b (0x48......) jumps, bl calls, bctr jumps through CTR, fadd is the floating-point unit's, the
// rest one statement on r14 (a local when non-volatile registers are).
em::Program program() {
    em::Program p;
    p.functions = {{0x82000000u, "sub_82000000"}, {0x82000020u, "sub_82000020"}, {0x82001000u, "callee"}};
    p.translate = [](std::uint32_t address, std::uint32_t w, std::uint32_t, const em::Names& n) -> std::optional<em::Translated> {
        if ((w >> 26) == 0x12) {
            const std::int32_t offset = static_cast<std::int32_t>(((w & 0x3FFFFFC) ^ 0x2000000) - 0x2000000);
            const std::uint32_t target = address + offset;
            if (w & 1) return em::Translated{n.call(target)};
            return em::Translated{n.jump(target)};
        }
        if (w == 0x4E800420) return em::Translated{n.jump_indirect(n.ctr() + ".u32")};
        if (w == 0xFC22182A) return em::Translated{"\t" + n.f(1) + ".f64 = 0;\n", true};
        if (w == 0xDEADBEEF) return std::nullopt;
        return em::Translated{"\t" + n.r(14) + ".u64 = 0;\n"};
    };
    return p;
}

}  // namespace

CB_TEST("recompile.emit.a_function_is_its_labels_its_instructions_and_its_ways_out", [] {
    em::Program p = program();
    p.switch_tables[0x82000010] = {3, {0x82000004, 0x82000020}};
    em::Function fn;
    fn.base = 0x82000000;
    fn.size = 0x20;
    fn.name = "sub_82000000";
    fn.words = {word(0x60000000, "nop"), word(0xFC22182A, "fadd"), word(0x4BFFFFFC, "b"), word(0x48000FF5, "bl"),
                word(0x60000000, "nop"), word(0x4E800420, "bctr", true), word(0xFC22182A, "fadd"), word(0x48001001, "bl")};
    fn.registers.non_volatile_as_local = true;
    const std::optional<std::string> text = em::write_function(fn, p);
    CB_CHECK(text.has_value());
    if (!text) return;
    const std::string& t = *text;
    CB_CHECK(t.starts_with("__attribute__((alias(\"__imp__sub_82000000\"))) PPC_WEAK_FUNC(sub_82000000);\nPPC_FUNC_IMPL(__imp__sub_82000000) {\n"
                           "\tPPC_FUNC_PROLOGUE();\n\tPPCRegister r14{};\n"));
    CB_CHECK(t.find("loc_82000004:\n\t// fadd x\n\tctx.fpscr.disableFlushMode();\n") != std::string::npos);   // a branch target
    CB_CHECK(t.find("\tgoto loc_82000004;\n") != std::string::npos);                                         // b inside
    CB_CHECK(t.find("\tcallee(ctx, base);\n") != std::string::npos);                                          // bl
    CB_CHECK(t.find("\tswitch (ctx.r3.u32) {\n\tcase 0:\n\t\tgoto loc_82000004;\n\tcase 1:\n\t\tPPC_CALL_INDIRECT_FUNC(ctx.ctr.u32);\n\t\treturn;\n"
                    "\tdefault:\n") != std::string::npos);                                                    // bctr with its table
    // after the call the flush mode is not known again: the next fadd sets it outright
    CB_CHECK(t.find("\t// fadd x\n\tctx.fpscr.disableFlushMode();\n\tctx.f1.f64 = 0;\n") != std::string::npos);
    // the last instruction is a call: the function runs on into the next one
    CB_CHECK(t.ends_with("\t// falls through to sub_82000020\n\tsub_82000020(ctx, base);\n\treturn;\n}\n\n"));
});

CB_TEST("recompile.emit.a_word_the_translator_declines_leaves_the_function_to_the_caller", [] {
    em::Function fn;
    fn.base = 0x82000000;
    fn.size = 8;
    fn.name = "sub_82000000";
    fn.words = {word(0x60000000, "nop"), word(0xDEADBEEF, "odd")};
    CB_CHECK(!em::write_function(fn, program()).has_value());
});

CB_TEST("recompile.emit.a_branch_to_no_known_function_goes_through_the_indirect_call_table", [] {
    em::Program p = program();
    std::string warned;
    p.warn = [&](const std::string& line) { warned = line; };
    em::Function fn;
    fn.base = 0x82000000;
    fn.size = 4;
    fn.name = "sub_82000000";
    fn.words = {word(0x48000101, "bl")};   // bl 0x82000100: no function there
    const std::optional<std::string> text = em::write_function(fn, p);
    CB_CHECK(text.has_value() && text->find("\tPPC_CALL_INDIRECT_FUNC(0x82000100u); // no function known at 82000100\n") != std::string::npos);
    CB_CHECK(warned.find("82000100") != std::string::npos);
});

CB_TEST("recompile.emit.the_program_is_its_headers_its_function_table_and_256_functions_to_a_file", [] {
    em::Settings s;
    s.skip_lr = true;
    s.non_volatile_as_local = true;
    em::Layout layout;
    layout.image_base = 0x82000000;
    layout.image_size = 0x100000;
    layout.code_begin = 0x82010000;
    layout.code_end = 0x82080000;
    layout.symbols = {{0x82010000u, "sub_82010000"}, {0x82010010u, "_xstart"}};
    layout.context_header = "struct PPCContext {};\n";
    const std::vector<em::File> files = em::write_files(s, layout, 300, [](std::size_t i) { return std::format("// f{}\n", i); });
    CB_CHECK_EQ(files.size(), std::size_t{6});
    if (files.size() != 6) return;
    CB_CHECK_EQ(files[0].name, std::string("ppc_config.h"));
    CB_CHECK(files[0].text.find("#define PPC_CONFIG_SKIP_LR\n#define PPC_CONFIG_NON_VOLATILE_AS_LOCAL\n\n#define PPC_IMAGE_BASE 0x82000000ull\n") != std::string::npos);
    CB_CHECK(files[0].text.find("#define PPC_CODE_SIZE 0x70000ull\n") != std::string::npos);
    CB_CHECK_EQ(files[1].text, std::string("#pragma once\n#include \"ppc_config.h\"\n\nstruct PPCContext {};\n"));
    CB_CHECK(files[2].text.ends_with("PPC_EXTERN_FUNC(sub_82010000);\nPPC_EXTERN_FUNC(_xstart);\n"));
    CB_CHECK(files[3].text.find("\t{ 0x82010010, _xstart },\n\t{ 0, nullptr }\n};\n") != std::string::npos);
    CB_CHECK_EQ(files[4].name, std::string("ppc_recomp.0.cpp"));
    CB_CHECK(files[4].text.starts_with("#include \"ppc_recomp_shared.h\"\n\n// f0\n") && files[4].text.ends_with("// f255\n"));
    CB_CHECK(files[5].name == "ppc_recomp.1.cpp" && files[5].text.ends_with("// f299\n"));
});

CB_TEST("recompile.emit.relocatable_code_names_no_address", [] {
    em::Program p = program();
    p.relocatable = true;
    const auto base = p.translate;
    p.translate = [base](std::uint32_t address, std::uint32_t w, std::uint32_t next, const em::Names& n) -> std::optional<em::Translated> {
        if (w == 0x3D608200) return em::Translated{"\tctx.r11.u64 = -2113929216;\n"};          // lis r11,0x8200
        if (w == 0x396BFFF8) return em::Translated{"\tctx.r11.u64 = ctx.r11.u64 - 8;\n"};      // addi r11,r11,-8
        if (w == 0x806B0010) return em::Translated{"\tctx.r3.u64 = PPC_LOAD_U32(ctx.r11.u32 + 16);\n"};   // lwz r3,16(r11)
        if ((w >> 26) == 0x12 && (w & 1)) {
            em::Translated t = *base(address, w, next, n);
            t.text = std::format("\tctx.lr = 0x{:X};\n", address + 4) + t.text;
            return t;
        }
        return base(address, w, next, n);
    };
    em::Function fn;
    fn.base = 0x82000000;
    fn.size = 0x14;
    fn.name = "sub_82000000";
    fn.words = {word(0x3D608200, "lis"), word(0x396BFFF8, "addi"), word(0x806B0010, "lwz"), word(0x48000FF5, "bl"), word(0x4BFFFFF0, "b", true)};
    const std::optional<std::string> text = em::write_function(fn, p);
    CB_CHECK(text.has_value());
    if (!text) return;
    const std::string& t = *text;
    CB_CHECK(t.find("\tPPC_FUNC_PROLOGUE();\n\tPPC_RELOC_PROLOGUE();\n") != std::string::npos);
    CB_CHECK(t.find("\tctx.r11.u64 = PPC_RI(0);\n") != std::string::npos);
    CB_CHECK(t.find("\tctx.r11.u64 = ctx.r11.u64 + PPC_RI(1);\n") != std::string::npos);
    CB_CHECK(t.find("PPC_LOAD_U32(ctx.r11.u32 + PPC_RI(2))") != std::string::npos);
    CB_CHECK(t.find("\tctx.lr = PPC_RL(4);\n\t(PPC_LOOKUP_FUNC(base, PPC_RL(3)))(ctx, base);\n") != std::string::npos);
    CB_CHECK(t.find("loc_0:\n") != std::string::npos);            // a label is its offset in the function
    CB_CHECK(t.find("\tgoto loc_0;\n") != std::string::npos);
    CB_CHECK(t.ends_with("}\n\n//@R 82000000 FFFFFFF8 10 82001000 82000010\n"));
});

CB_TEST("recompile.emit.a_relocated_value_in_every_form_the_translator_writes", [] {
    em::Program p = program();
    p.relocatable = true;
    const auto base = p.translate;
    p.translate = [base](std::uint32_t address, std::uint32_t w, std::uint32_t next, const em::Names& n) -> std::optional<em::Translated> {
        if (w == 0x656B8007) return em::Translated{"\tctx.r11.u64 = ctx.r11.u64 | UINT64_C(0x80070000);\n"};   // oris r11,r11,0x8007
        if (w == 0x852A0088) return em::Translated{"\tctx.r9.u64 = PPC_LOAD_U32(ctx.r10.u64 + 136ull);\n\tctx.r10.u64 = ctx.r10.u64 + 136ull;\n"};   // lwzu r9,136(r10)
        if (w == 0x386A0008) return em::Translated{"\tctx.r3.u64 = ctx.r10.u64 - 8ull;\n"};   // addi r3,r10,8 written as no translator does: not the value
        if (w == 0x3D4A8000) return em::Translated{"\tctx.r10.u64 = ctx.r10.u64 - UINT64_C(0x80000000);\n"};   // subis r10,r10,0x8000
        return base(address, w, next, n);
    };
    em::Function fn;
    fn.base = 0x82000000;
    fn.size = 0x14;
    fn.name = "sub_82000000";
    fn.words = {word(0x656B8007, "oris"), word(0x852A0088, "lwzu"), word(0x386A0008, "addi"), word(0x3D4A8000, "subis"), word(0x4E800020, "blr", true)};
    const std::optional<std::string> text = em::write_function(fn, p);
    CB_CHECK(text.has_value());
    if (!text) return;
    const std::string& t = *text;
    CB_CHECK(t.find("\tctx.r11.u64 = ctx.r11.u64 | PPC_RL(0);\n") != std::string::npos);
    // the update form's offset is the access's and the update's: one value
    CB_CHECK(t.find("PPC_LOAD_U32(ctx.r10.u64 + PPC_RI(1));\n\tctx.r10.u64 = ctx.r10.u64 + PPC_RI(1);\n") != std::string::npos);
    CB_CHECK(t.find("\tctx.r3.u64 = ctx.r10.u64 - 8ull;\n") != std::string::npos);
    CB_CHECK(t.find("\tctx.r10.u64 = ctx.r10.u64 + PPC_RI(2);\n") != std::string::npos);   // x - 0x80000000 is x + the value
    CB_CHECK(t.ends_with("}\n\n//@R 80070000 88 80000000\n"));
});

CB_TEST("recompile.emit.a_mid_assembly_hook_calls_the_runtime", [] {
    em::Program p = program();
    p.hooks[0x82000004] = {"Before", {"r3", "ctr", "cr6", "f1", "v5"}};
    em::MidAsmHook cond{"Choose", {"r31"}};
    cond.jump_address_on_true = 0x82000000;
    cond.return_on_false = true;
    p.hooks[0x82000008] = cond;
    em::MidAsmHook after{"After", {}};
    after.after_instruction = true;
    after.ret = true;
    p.hooks[0x8200000C] = after;
    em::Function fn;
    fn.base = 0x82000000;
    fn.size = 0x10;
    fn.name = "sub_82000000";
    fn.words = {word(0x60000000, "nop"), word(0x60000000, "nop"), word(0x60000000, "nop"), word(0x60000000, "nop")};
    fn.registers.cr_as_local = true;
    const std::optional<std::string> text = em::write_function(fn, p);
    CB_CHECK(text.has_value());
    if (!text) return;
    const std::string& t = *text;
    CB_CHECK(t.starts_with("extern void Before(PPCRegister& r3, PPCRegister& ctr, PPCCRRegister& cr6, PPCRegister& f1, PPCVRegister& v5);\n\n"
                           "extern bool Choose(PPCRegister& r31);\n\nextern void After();\n\n"));
    CB_CHECK(t.find("\tBefore(ctx.r3, ctx.ctr, cr6, ctx.f1, ctx.v5);\n\t// nop x\n") != std::string::npos);
    CB_CHECK(t.find("\tif (Choose(ctx.r31)) {\n\t\tgoto loc_82000000;\n\t}\n\telse {\n\t\treturn;\n\t}\n") != std::string::npos);
    CB_CHECK(t.find("loc_82000000:\n") != std::string::npos);   // a hook's jump target is a label
    CB_CHECK(t.find("\t// nop x\n\tctx.r14.u64 = 0;\n\tAfter();\n\treturn;\n") != std::string::npos);
    CB_CHECK(t.find("\tPPCCRRegister cr6{};\n") != std::string::npos);
});
