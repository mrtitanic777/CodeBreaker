// recompile/emit: the function writer, on a made-up function and a translator that writes each word's mnemonic and takes the
// ways out the writer hands it. That a title's files come out as XenonRecomp wrote them is step 4's proof (docs/xbox360/recompiler.md).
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
