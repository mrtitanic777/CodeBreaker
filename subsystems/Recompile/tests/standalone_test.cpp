// cb-unity: alone (file-local names that other files in a batch also use)
// recompile/standalone: one function as a file of its own, the trap for a word the translator declines, the runtime's headers, and
// compiling the output. The function is written by the one function writer (recompile/emit) from the p-code translator on the Xenon's
// description; the recompile.emit.*, recompile.pcode_emit.* and recompile.driver.* tests pin those, and Xenia's instruction tests
// (recompile.x360.*) that the instructions compute what the console computes. This pins what is standalone's own.
//
// Where a test compiles the output it needs clang-cl (the Visual Studio install, as the projects use) and the runtime's context header
// (src/xbox360/runtime/ppc_shared/ppc_context.h): without clang-cl it says SKIP and passes the rest.
#include "recompile/standalone.hpp"

#include <filesystem>
#include <format>
#include <iostream>
#include <memory>
#include <optional>
#include <string>

#include "base/config.hpp"
#include "base/tree_config.hpp"
#include "core/error.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "recompile/pcode_emit.hpp"
#include "recompile/switches.hpp"
#include "recompile/test_ppc.hpp"
#include "recompile/xenon.hpp"

namespace cb {
namespace {

namespace sa = recompile::standalone;
namespace rc = recompile;

constexpr std::uint32_t kProgramVa = 0x82100000;   // where the made program of config_code.bin loads

std::filesystem::path sa_xenon_sla() {
    std::filesystem::path dir = config::current().checkout_root() / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (const std::optional<std::string> env = env::get("CB_LANGUAGES_DIR"); env && !env->empty()) dir = fs::from_text(env.value());
    return dir / "ppc_64_xenonexact_be.sla";
}

const rc::pcode_emit::Translator& sa_translator() {
    static const rc::pcode_emit::Translator t(sa_xenon_sla());
    return t;
}

// The p-code translator as the function writer asks for it, and the words as CodeBreaker's disassembler reads them.
rc::emit::Translator sa_translate() { return rc::xenon::pcode_translator(sa_translator(), std::make_shared<rc::xenon::Translation>()); }
rc::driver::WordDecoder sa_decode() { return rc::driver::sleigh_words(sa_translator()); }

std::filesystem::path sa_context_header() { return config::current().checkout_root() / "subsystems" / "Xbox360" / "src" / "xbox360" / "runtime" / "ppc_shared" / "ppc_context.h"; }


}  // namespace

// F1 of the made program (config_code.bin): calls X, tail-jumps to Y, branches conditionally to Z, and has a branch inside itself.
CB_TEST("recompile.standalone.a_function_with_its_calls_labels_and_words", [] {
    const Bytes code = fs::read_file(testing::data_path("recompile/testdata/config_code.bin"));
    const sa::One f1 = sa::write_one(kProgramVa, ByteView(code).subspan(0, 0x44), 0x40, sa_translate(), sa_decode());
    CB_CHECK(f1.called == (std::set<std::uint32_t>{kProgramVa + 0x100, kProgramVa + 0x180, kProgramVa + 0x1C0}));
    CB_CHECK_EQ(f1.words, std::size_t{16});
    CB_CHECK_EQ(f1.labels, std::size_t{1});
    CB_CHECK(f1.text.starts_with("#include \"ppc_recomp_shared.h\"\n\nPPC_EXTERN_FUNC(sub_82100100);\nPPC_EXTERN_FUNC(sub_82100180);\nPPC_EXTERN_FUNC(sub_821001C0);\n\n"));
    CB_CHECK(f1.text.find("PPC_FUNC_IMPL(__imp__sub_82100000) {\n") != std::string::npos);
    CB_CHECK(f1.text.find("loc_82100030:\n") != std::string::npos);
    CB_CHECK(f1.text.find("\tsub_82100100(ctx, base);\n") != std::string::npos);   // (a call, by name)
    CB_CHECK(f1.log.empty());
});

CB_TEST("recompile.standalone.function_edges", [] {
    // no code: the frame of a function and nothing in it
    const sa::One none = sa::write_one(kProgramVa, ByteView(), 0, sa_translate(), sa_decode());
    CB_CHECK_EQ(none.words, std::size_t{0});
    CB_CHECK(none.called.empty());
    CB_CHECK_EQ(none.text.find("PPC_EXTERN_FUNC"), std::string::npos);
    CB_CHECK(none.text.find("PPC_FUNC_IMPL(__imp__sub_82100000) {\n\tPPC_FUNC_PROLOGUE();\n") != std::string::npos);
    // a size that is not a whole number of words is read down to one; a body shorter than its size gives what it has
    const Bytes blr_and_a_half = {0x4E, 0x80, 0x00, 0x20, 0x4E, 0x80};
    const sa::One one = sa::write_one(kProgramVa, blr_and_a_half, 6, sa_translate(), sa_decode());
    CB_CHECK_EQ(one.words, std::size_t{1});
    CB_CHECK(one.text.find("\treturn;\n") != std::string::npos);
    CB_CHECK_EQ(sa::write_one(kProgramVa, blr_and_a_half, 64, sa_translate(), sa_decode()).words, std::size_t{1});
});

CB_TEST("recompile.standalone.a_word_the_translator_declines_is_a_trap", [] {
    // a translator that declines every `blr` and writes nothing else
    const rc::emit::Translator declines = [](std::uint32_t, std::uint32_t word, std::uint32_t, const rc::emit::Names&) -> std::optional<rc::emit::Translated> {
        if (word == 0x4E800020) return std::nullopt;
        return rc::emit::Translated{"\t// written\n", false, false};
    };
    const auto counts = std::make_shared<sa::Counts>();
    const Bytes code = {0x60, 0x00, 0x00, 0x00, 0x4E, 0x80, 0x00, 0x20};   // nop; blr
    const sa::One one = sa::write_one(kProgramVa, code, 8, sa::trapping(declines, sa_decode(), counts), sa_decode());
    CB_CHECK_EQ(counts->instructions, std::size_t{2});
    CB_CHECK_EQ(counts->translated, std::size_t{1});
    CB_CHECK_EQ(counts->declined, std::size_t{1});
    CB_CHECK(one.text.find("\t__builtin_trap(); // not translated: blr") != std::string::npos);
    CB_CHECK(one.text.find("\t// written\n") != std::string::npos);
    // without the trap the writer gives the function up
    CB_CHECK_THROWS_AS(ToolError, (void)sa::write_one(kProgramVa, code, 8, declines, sa_decode()));
});

// A real switch: `cmplwi / bgt / lis / addi / slwi / lwzx / mtctr / bctr` over a table of four cases in the image, found by the
// finder the project paths use (recompile/switches) and written by the function writer as a C++ switch.
CB_TEST("recompile.standalone.a_switch_is_a_cxx_switch", [] {
    using namespace rc::test;
    constexpr std::uint32_t kBase = 0x82000000;
    Mem m(kBase, 0x10000);
        const std::uint32_t end = m.code(kBase + 0x100, {cmplwi(6, 11, 3), bgt(6, 0x40), lis(12, 0x8200), addi(12, 12, 0x1000), slwi(0, 11, 2),
                                                      lwzx(10, 12, 0), mtctr(10), kBctrWord});
    for (std::uint32_t i = 0; i < 4; ++i) m.u32(kBase + 0x1000 + 4 * i, kBase + 0x200 + 0x10 * i);
    for (std::uint32_t i = 0; i < 4; ++i) m.u32(kBase + 0x200 + 0x10 * i, blr());
    rc::switches::CodeImage image;
    image.base = kBase;
    image.data = m.bytes;
    image.code_begin = kBase + 0x100;
    image.code_end = end;
    const rc::switches::Found found = rc::switches::find(image);
    CB_CHECK_EQ(found.tables.size(), std::size_t{1});
    if (found.tables.empty()) return;
    const rc::switches::SwitchTable& table = found.tables.front();
    CB_CHECK_EQ(table.bctr, end - 4);
    CB_CHECK_EQ(table.labels.size(), std::size_t{4});

    const auto write = [&](std::uint32_t size) {
        rc::emit::Function fn;
        fn.base = kBase + 0x100;
        fn.size = size;
        fn.name = "sub_82000100";
        const rc::driver::WordDecoder decode = sa_decode();
        for (std::uint32_t at = 0; at < size; at += 4) {
            fn.words.push_back(decode(fn.base + at, (std::uint32_t{m.bytes[0x100 + at]} << 24) | (std::uint32_t{m.bytes[0x101 + at]} << 16) |
                                                        (std::uint32_t{m.bytes[0x102 + at]} << 8) | m.bytes[0x103 + at]));
        }
        rc::emit::Program program;
        program.functions = {{fn.base, fn.name}};
        for (std::uint32_t i = 0; i < 4; ++i) program.functions.emplace(kBase + 0x200 + 0x10 * i, std::format("sub_{:X}", kBase + 0x200 + 0x10 * i));
        program.switch_tables.emplace(table.bctr, rc::emit::SwitchTable{table.index_reg, table.labels});
        program.translate = sa_translate();
        return rc::emit::write_function(fn, program).value();
    };
    // a case outside the function is an error the writer reports (as XenonRecomp does: the analysis makes a function that holds a switch run
    // to the end of its last case, so a program has none)
    const std::string outside = write(end - (kBase + 0x100));
    CB_CHECK(outside.find("\t\t// ERROR: 0x82000200\n") != std::string::npos);
    // cases inside it are gotos to labels
    const std::string inside = write(0x140);
    CB_CHECK(inside.find("\tcase 0:\n\t\tgoto loc_82000200;\n") != std::string::npos);
    CB_CHECK(inside.find("loc_82000230:\n") != std::string::npos);
});

CB_TEST("recompile.standalone.the_runtimes_headers", [] {
    const std::vector<rc::emit::File> files = sa::runtime_files("// the context header\n");
    CB_CHECK_EQ(files.size(), std::size_t{3});
    CB_CHECK_EQ(files[0].name, "ppc_config.h");
    CB_CHECK_EQ(files[1].name, "ppc_context.h");
    CB_CHECK_EQ(files[2].name, "ppc_recomp_shared.h");
    CB_CHECK(files[1].text.ends_with("// the context header\n"));
    CB_CHECK(files[2].text.find("PPC_EXTERN_FUNC") == std::string::npos);   // (no functions to declare)
});

CB_TEST("recompile.standalone.the_output_compiles_against_the_runtimes_context_header", [] {
    // clang-cl of the Visual Studio install, with its environment
    fs::ScopedTempDir state("cb-standalone-state");
    rc::xenon::Config xc;
    xc.checkout_root = std::filesystem::path(CB_SOURCE_DIR).parent_path();
    xc.state_dir = state.path();
    xc.visual_studio = cb::testing::config_of_this_tree().path("visual_studio");
    sa::Compiler compiler;
    try {
        rc::xenon::Xenon tool(xc);
        compiler = {tool.clang_cl(), tool.msvc_env(), tool.simde_dir()};
    } catch (const ToolError& e) {
        throw testing::Skipped(std::string("needs clang-cl (Visual Studio) and the XenonRecomp sources: ") + e.what());
    }
    const Bytes code = fs::read_file(testing::data_path("recompile/testdata/config_code.bin"));
    const sa::One f1 = sa::write_one(kProgramVa, ByteView(code).subspan(0, 0x44), 0x40, sa_translate(), sa_decode());
    fs::ScopedTempDir dir("cb-standalone-compile");
    for (const rc::emit::File& f : sa::runtime_files(fs::read_text(sa_context_header()))) fs::write_text(dir.path() / fs::from_text(f.name), f.text);
    fs::write_text(dir.path() / "f.cpp", f1.text);
    const sa::CompileCheck good = sa::check_compiles(dir.path(), std::vector<std::string>{"f.cpp"}, compiler);
    if (!good.compiles.value_or(false)) std::cout << good.message << "\n";
    CB_CHECK(good.compiles.value_or(false));
    // a file that does not compile is reported, with the compiler's complaint
    fs::write_text(dir.path() / "bad.cpp", "#include \"ppc_recomp_shared.h\"\nint x = ;\n");
    const sa::CompileCheck bad = sa::check_compiles(dir.path(), std::vector<std::string>{"f.cpp", "bad.cpp"}, compiler, 2);
    CB_CHECK(bad.compiles.has_value() && !*bad.compiles);
    CB_CHECK(bad.message.starts_with("bad.cpp:\n"));
    // no compiler is no verdict
    const sa::CompileCheck none = sa::check_compiles(dir.path(), std::vector<std::string>{"f.cpp"}, {dir.path() / "no-such.exe", {}, compiler.simde});
    CB_CHECK(!none.compiles.has_value());
    CB_CHECK(none.message.find("no C++ compiler") != std::string::npos);
});

}  // namespace cb
