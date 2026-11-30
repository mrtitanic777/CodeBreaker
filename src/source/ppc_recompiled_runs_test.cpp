// source/ppc_recompiled_runs_test.cpp -- recompiled PowerPC runs and gives the answers the C it was compiled from gives.
//
// Each case is C compiled with the Xbox 360 compiler (settings.json: powerpc_tools), its PowerPC recompiled to C++ by the p-code translator
// (recompile/standalone), built with clang-cl against the runtime's ppc_context.h (the context the recompiled projects run on), run, and compared
// with the same computation done here. Also: two functions dispatched through the indirect-call table, a function reading big-endian guest
// memory, and VMX128 words decoded first. A machine without the compiler, clang-cl or the runtime's header prints SKIP. (It sits in area source
// because that area sees both the compiler's wrapper and the recompiler.)
//
// Names here are file-local to this unity unit: every one starts with `rr_`.
#include <chrono>
#include <cmath>
#include <cstdint>
#include <format>
#include <iostream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "base/config.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/text.hpp"
#include "core/testing.hpp"
#include "decompile/vmx128.hpp"
#include "recompile/disassemble.hpp"
#include "recompile/pcode_emit.hpp"
#include "recompile/standalone.hpp"
#include "recompile/xenon.hpp"
#include "engine/pipeline_ppc.hpp"

namespace rcp = cb::recompile::standalone;
namespace rcx = cb::recompile::xenon;
namespace stdfs = std::filesystem;
using cb::Bytes;

namespace {

constexpr std::uint32_t kRrVa = 0x82000000;

struct RrTools {
    stdfs::path cl;                       // the PowerPC compiler
    std::shared_ptr<rcx::Xenon> xenon;    // clang-cl and its environment, the runtime's headers
    stdfs::path sla;                      // the Xenon's description
    std::string context_header;           // the runtime's ppc_context.h
};

// The tools, or why not.
std::optional<RrTools> rr_tools(std::string& why) {
    try {
        const cb::config::Config config = cb::config::Config::load(cb::config::current().main_checkout());
        const std::optional<stdfs::path> folder = config.path("powerpc_tools");
        std::error_code ec;
        if (!folder || !stdfs::is_regular_file(*folder / "cl.exe", ec)) {
            why = "no PowerPC compiler set up";
            return std::nullopt;
        }
        static const cb::fs::ScopedTempDir state("cb-ppc-runs-state");   // (where the tool chain keeps what it makes)
        rcx::Config xc;
        xc.checkout_root = stdfs::path(CB_SOURCE_DIR).parent_path();
        xc.state_dir = state.path();
        xc.visual_studio = config.path("visual_studio");
        auto xenon = std::make_shared<rcx::Xenon>(xc);
        xenon->clang_cl();   // (a ToolError: no clang-cl)
        xenon->msvc_env();
        const stdfs::path header = xenon->context_header();
        if (!stdfs::is_regular_file(header, ec)) {
            why = "the runtime's ppc_context.h is not in the tree (src/recompile/xenonrecomp/XenonUtils)";
            return std::nullopt;
        }
        RrTools tools{*folder / "cl.exe", xenon, xc.checkout_root / "src" / "decompile" / "engine" / "languages" / "ppc_64_xenonexact_be.sla",
                      cb::text::replace_all(cb::fs::read_text(header), "\r\n", "\n")};
        return tools;
    } catch (const cb::Error& e) {
        why = e.what();
        return std::nullopt;
    }
}

cb::recompile::disassemble::Disassembler& rr_dis() {
    static cb::recompile::disassemble::Disassembler dis(
        [](std::uint32_t word) -> std::optional<std::pair<std::string, std::string>> {
            if (const auto decoded = cb::decompile::vmx128::decode(word)) return std::make_pair(decoded->mnemonic, decoded->operands);
            return std::nullopt;
        });
    return dis;
}

const cb::recompile::pcode_emit::Translator& rr_translator(const RrTools& tools) {
    static const cb::recompile::pcode_emit::Translator translator(tools.sla);
    return translator;
}

// The function at `va` as the p-code translator writes it, and what it declined (none: the case fails).
rcp::One rr_write(const RrTools& tools, cb::ByteView bytes, std::uint32_t va, rcp::Counts& declined) {
    const cb::recompile::driver::WordDecoder decode = cb::recompile::driver::sleigh_words(rr_translator(tools));
    const auto counts = std::make_shared<rcp::Counts>();
    rcp::One one = rcp::write_one(va, bytes, static_cast<std::uint32_t>(bytes.size()),
                                  rcp::trapping(rcx::pcode_translator(rr_translator(tools), std::make_shared<rcx::Translation>()), decode, counts), decode);
    declined = *counts;
    return one;
}

// One C function compiled with the Xbox 360 compiler and recompiled at `va`: its C++ (every instruction translated, or the case fails).
std::string rr_leaf(const RrTools& tools, const cb::fs::ScopedTempDir& work, std::string_view csrc, std::string_view name, std::uint32_t va) {
    const auto built = cb::engine::pipeline::ppc_compile_function(tools.cl, "", csrc, name, "/O2", work.path());
    CB_CHECK(built.has_value());
    if (!built) return {};
    rcp::Counts counts;
    const rcp::One one = rr_write(tools, built->bytes, va, counts);
    CB_CHECK_EQ(counts.declined, std::size_t{0});
    return one.text;
}

// Build a harness against the runtime a generated project uses (ppc_context.h: its PPCContext, FPSCR and SIMD layer are all inline) and run it:
// its output, split at white space.
std::vector<std::string> rr_run(const RrTools& tools, const std::string& harness) {
    cb::fs::ScopedTempDir dir("cb-ppc-run");
    for (const cb::recompile::emit::File& f : rcp::runtime_files(tools.context_header)) cb::fs::write_text(dir.path() / cb::fs::from_text(f.name), f.text);
    cb::fs::write_text(dir.path() / "t.cpp", harness);
    cb::process::ProcessSpec build;
    const stdfs::path exe = dir.path() / "t.exe";
    build.argv = {cb::fs::to_text(tools.xenon->clang_cl()), "/nologo", "/std:c++20", "/O1", "-fno-strict-aliasing", "-Wno-everything",
                  "/I" + cb::fs::to_text(dir.path()), "/I" + cb::fs::to_text(tools.xenon->source_dir() / "thirdparty" / "simde"),
                  "/Fe" + cb::fs::to_text(exe), "/Fo" + cb::fs::to_text(dir.path()) + "/", cb::fs::to_text(dir.path() / "t.cpp")};
    build.env = tools.xenon->msvc_env();
    build.timeout = std::chrono::minutes(10);
    const cb::process::ProcessResult compiled = cb::process::run(build);
    if (compiled.exit_code != 0) {
        std::cout << "clang-cl: " << std::string(compiled.out.begin(), compiled.out.end()).substr(0, 600) << std::string(compiled.err.begin(), compiled.err.end()).substr(0, 600) << "\n";
        CB_CHECK(false);
        return {};
    }
    cb::process::ProcessSpec run;
    run.argv = {cb::fs::to_text(exe)};
    run.timeout = std::chrono::seconds(60);
    const cb::process::ProcessResult ran = cb::process::run(run);
    CB_CHECK(ran.ok());
    std::istringstream in(std::string(ran.out.begin(), ran.out.end()));
    std::vector<std::string> words;
    for (std::string w; in >> w;) words.push_back(w);
    return words;
}

// (`ppc_call_indirect` is the harness's own: an indirect call goes to it, with the context, the memory and the guest address)
const char* const kRrPrologue =
    "#define PPC_CALL_INDIRECT_FUNC(x) ppc_call_indirect(ctx, base, static_cast<uint32_t>(x))\n#include \"ppc_recomp_shared.h\"\n#include <cstdio>\n"
    "void ppc_call_indirect(PPCContext&, uint8_t*, uint32_t) {}\n";

const char* const kRrPrologueNoDefinition =
    "#define PPC_CALL_INDIRECT_FUNC(x) ppc_call_indirect(ctx, base, static_cast<uint32_t>(x))\n#include \"ppc_recomp_shared.h\"\n#include <cstdio>\n"
    "void ppc_call_indirect(PPCContext&, uint8_t*, uint32_t);\n";

std::int32_t rr_wrap(std::int64_t v) { return static_cast<std::int32_t>(static_cast<std::uint32_t>(v)); }

struct RrIntCase {
    const char* expr;
    std::int32_t a, b;
    std::int32_t want;   // C's value with the 32-bit wrap, the truncating division and the unsigned shift
};

}  // namespace

// test_integer_leaves
CB_TEST("source.ppc_recompiled.integer_leaves_give_what_the_c_gives", [] {
    std::string why;
    const auto tools = rr_tools(why);
    if (!tools) {
        std::cout << "SKIP " << why << "\n";
        return;
    }
    const RrIntCase cases[] = {
        {"a + b", 7, 5, rr_wrap(7 + 5)},
        {"a * 3 + b", 7, 5, rr_wrap(7 * 3 + 5)},
        {"a * b", 6, 7, rr_wrap(6 * 7)},
        {"(a << 4) - b", 10, 3, rr_wrap((10 << 4) - 3)},
        {"(a & b) | 7", 0x33, 0x14, rr_wrap((0x33 & 0x14) | 7)},
        {"a - b * 2", 100, 9, rr_wrap(100 - 9 * 2)},
        {"a * a + b * b", 8, 6, rr_wrap(8 * 8 + 6 * 6)},
        {"a / b + a % b", -37, 5, rr_wrap(-37 / 5 + -37 % 5)},
        {"(unsigned)a >> (b & 31)", -1, 7, rr_wrap(0xFFFFFFFFu >> 7)},
        {"a > b ? a - b : b - a", 3, 11, rr_wrap(11 - 3)},
    };
    cb::fs::ScopedTempDir work("cb-ppc-leaf");
    for (const RrIntCase& c : cases) {
        const std::string cpp = rr_leaf(*tools, work, std::format("int f(int a, int b) {{ return {}; }}\n", c.expr), "f", kRrVa);
        const std::vector<std::string> out = rr_run(
            *tools, std::string(kRrPrologue) + cpp +
                        std::format("\nint main() {{ alignas(64) static uint8_t mem[1 << 20]; PPCContext ctx{{}}; ctx.r1.u32 = 0x8000; ctx.r3.s64 = {}; ctx.r4.s64 = {}; "
                                    "sub_{:08X}(ctx, mem); std::printf(\"%d\\n\", ctx.r3.s32); }}\n",
                                    c.a, c.b, kRrVa));
        CB_CHECK(!out.empty());
        if (!out.empty()) CB_CHECK_EQ(std::stoi(out[0]), c.want);
    }
});

// test_floating_point
CB_TEST("source.ppc_recompiled.floating_point_gives_what_the_c_gives", [] {
    std::string why;
    const auto tools = rr_tools(why);
    if (!tools) {
        std::cout << "SKIP " << why << "\n";
        return;
    }
    cb::fs::ScopedTempDir work("cb-ppc-leaf");
    const std::string cpp = rr_leaf(*tools, work, "float f(float a, float b) { return a * b - a * a; }\n", "f", kRrVa);
    const std::vector<std::string> out =
        rr_run(*tools, std::string(kRrPrologue) + cpp +
                           std::format("\nint main() {{ alignas(64) static uint8_t mem[1 << 20]; PPCContext ctx{{}}; ctx.r1.u32 = 0x8000; ctx.f1.f64 = 2.5; ctx.f2.f64 = 4.0; "
                                       "sub_{:08X}(ctx, mem); std::printf(\"%.4f\\n\", ctx.f1.f64); }}\n",
                                       kRrVa));
    CB_CHECK(!out.empty());
    if (!out.empty()) CB_CHECK(std::abs(std::stod(out[0]) - 3.75) < 1e-6);   // (no constants: the harness maps no data)
});

// test_loop_over_memory: a loop summing big-endian words of guest memory; the loads byte-swap as the console's do.
CB_TEST("source.ppc_recompiled.a_loop_over_big_endian_memory", [] {
    std::string why;
    const auto tools = rr_tools(why);
    if (!tools) {
        std::cout << "SKIP " << why << "\n";
        return;
    }
    cb::fs::ScopedTempDir work("cb-ppc-leaf");
    const std::string cpp =
        rr_leaf(*tools, work, "int f(const int *p, int n) { int s = 0; while (n-- > 0) s += *p++; return s; }\n", "f", kRrVa);
    const std::int32_t words[] = {3, -7, 1000, 123456, 5};
    std::string init;
    int sum = 0;
    for (std::size_t i = 0; i < std::size(words); ++i) {
        sum += words[i];
        const std::uint32_t w = static_cast<std::uint32_t>(words[i]);
        for (int k = 0; k < 4; ++k) init += std::format("mem[0x1000 + {}] = {}; ", 4 * i + k, (w >> (24 - 8 * k)) & 0xFF);
    }
    const std::vector<std::string> out = rr_run(
        *tools, std::string(kRrPrologue) + cpp +
                    std::format("\nint main() {{ alignas(64) static uint8_t mem[1 << 20]; {} PPCContext ctx{{}}; ctx.r1.u32 = 0x8000; ctx.r3.u32 = 0x1000; "
                                "ctx.r4.s64 = {}; sub_{:08X}(ctx, mem); std::printf(\"%d\\n\", ctx.r3.s32); }}\n",
                                init, std::size(words), kRrVa));
    CB_CHECK(!out.empty());
    if (!out.empty()) CB_CHECK_EQ(std::stoi(out[0]), sum);
});

// test_indirect_call_table: two functions dispatched through the table of function pointers by guest address.
CB_TEST("source.ppc_recompiled.the_indirect_call_table_dispatches_by_guest_address", [] {
    std::string why;
    const auto tools = rr_tools(why);
    if (!tools) {
        std::cout << "SKIP " << why << "\n";
        return;
    }
    cb::fs::ScopedTempDir work("cb-ppc-leaf");
    const std::uint32_t a = 0x82001000, b = 0x82002000;
    const std::string dbl = rr_leaf(*tools, work, "int dbl(int x) { return x * 2; }\n", "dbl", a);
    const std::string inc = rr_leaf(*tools, work, "int inc(int x) { return x + 10; }\n", "inc", b);
    const std::vector<std::string> out = rr_run(
        *tools, std::string(kRrPrologueNoDefinition) + dbl + inc +
                    std::format(R"(
struct Mapping {{ uint32_t addr; PPCFunc* func; }};
static Mapping table[] = {{{{0x{0:08X}, sub_{0:08X}}}, {{0x{1:08X}, sub_{1:08X}}}, {{0, nullptr}}}};
void ppc_call_indirect(PPCContext& ctx, uint8_t* base, uint32_t addr) {{
    for (auto* m = table; m->func; ++m) if (m->addr == addr) {{ m->func(ctx, base); return; }}
}}
int main() {{ alignas(64) static uint8_t mem[1 << 20]; PPCContext ctx{{}}; ctx.r1.u32 = 0x8000; ctx.r3.s64 = 5;
    ctx.ctr.u32 = 0x{0:08X}; ppc_call_indirect(ctx, mem, ctx.ctr.u32);
    ctx.ctr.u32 = 0x{1:08X}; ppc_call_indirect(ctx, mem, ctx.ctr.u32);
    std::printf("%d\n", ctx.r3.s32); }}
)",
                                a, b));
    CB_CHECK(!out.empty());
    if (!out.empty()) CB_CHECK_EQ(std::stoi(out[0]), 20);   // (5 * 2, then + 10)
});

// test_vmx128_first: a VMX128 word is read as VMX128, not as the later instruction a stock decoder makes of it, and the p-code translator writes it.
CB_TEST("source.ppc_recompiled.a_vmx128_word_is_read_as_vmx128", [] {
    const std::uint32_t word = 0x102320C3;   // lvx128 v1,r3,r4
    const Bytes code = {0x10, 0x23, 0x20, 0xC3};
    const auto rows = rr_dis().listing(code, kRrVa, 0, 1);
    CB_CHECK_EQ(rows.size(), std::size_t{1});
    if (rows.empty()) return;
    CB_CHECK_EQ(rows[0].mnemonic, "lvx128");
    CB_CHECK_EQ(rows[0].operands, "v1,r3,r4");
    CB_CHECK_EQ(rows[0].word, word);
    std::string why;
    const auto tools = rr_tools(why);
    if (!tools) {
        std::cout << "SKIP " << why << "\n";
        return;
    }
    rcp::Counts counts;
    const rcp::One one = rr_write(*tools, code, kRrVa, counts);
    CB_CHECK_EQ(counts.instructions, std::size_t{1});
    CB_CHECK_EQ(counts.declined, std::size_t{0});   // (translated, not a trap)
    CB_CHECK(one.text.find("not translated") == std::string::npos);
    CB_CHECK(one.text.find("lvx128") != std::string::npos);   // (the comment: the description reads it as the same instruction)
});
