// What the decompiler engine makes of 64-bit x86 code, a few instructions at a time: the real program, run on a description of the bytes.
#include "decompile/decompiler.hpp"

#include <algorithm>
#include <cstdio>
#include <map>
#include <memory>
#include <optional>
#include <regex>
#include <string>
#include <vector>

#include "core/fs.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"
#include "decompile/decompiler_internal.hpp"
#include "l2/l2.hpp"

namespace dc = cb::decompile::decompiler;
namespace stdfs = std::filesystem;

namespace {

// (nothing is asked of the rest of CodeBreaker; the texts are the engine's own)
class NoEnvironment final : public dc::Environment {
public:
    cb::decompile::describe::Knowledge& knowledge() override { return knowledge_; }
    const cb::translate::native_l2::Library& library() override {
        static const cb::translate::native_l2::Library none(std::make_shared<cb::translate::native_l2::StandIn>());
        return none;
    }
    std::map<std::string, std::string> import_dlls(const stdfs::path&) override { return {}; }
    std::optional<std::uint32_t> argument_bytes(std::string_view, std::string_view) override { return std::nullopt; }
    std::optional<std::vector<cb::decompile::struct_text::Structure>> recover_structures(const stdfs::path&) override { return std::nullopt; }
    cb::decompile::describe::PowerPcFacts powerpc_facts(const stdfs::path&) override { return {}; }
    std::vector<dc::Va> powerpc_functions(const stdfs::path&) override { return {}; }

private:
    cb::decompile::describe::NoKnowledge knowledge_;
};

// The C of the functions at the places given, in code that is at 140001000.
std::map<std::string, std::string> x64_texts(const cb::Bytes& code, const std::string& functions) {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    cb::fs::ScopedTempDir dir{"cb-decompiler-x64-test"};
    cb::base::cache::Config config;
    config.state_dir = dir.path() / "cache";
    config.shared_dir = dir.path() / "shared";
    cb::base::cache::Cache cache(config);
    NoEnvironment environment;
    dc::Context c;
    c.settings.checkout = stdfs::path(CB_SOURCE_DIR).parent_path();
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    c.settings.struct_recovery = "all";
    c.cache = &cache;
    c.environment = &environment;
    c.limits.workers.workers = 1;
    c.limits.min_free_gb = 0.0;
    c.limits.slot_dir = dir.path() / "slots";
    c.scratch = dir.path() / "scratch";
    cb::fs::write_file(dir.path() / "describe.bin", code);
    cb::fs::write_text(dir.path() / "description.txt", "arch\tx86:LE:64:default:windows\nbytes\t140001000\t" + cb::fs::to_text(dir.path() / "describe.bin") +
                                                           "\t0\t" + std::to_string(code.size()) + "\n" + functions);
    std::map<std::string, std::string> out;
    const auto texts = dc::Decompiler(c).run(dir.path() / "description.txt").texts;
    for (const auto& [name, text] : texts) out[name] = text;
    return out;
}

bool dx_has(const std::string& text, std::string_view part) { return text.find(part) != std::string::npos; }

}  // namespace

// A switch over a value its program knows to be one of three checks no bound: the table's length is what the description says. Without it the whole function was lost.
CB_TEST("decompile.decompiler_x64.a_switch_that_checks_no_bound_has_as_many_cases_as_its_table", [] {
    // mov rax, [rcx] / lea rdx, [140001030] / movsxd rcx, [rdx + rax*4] / add rcx, rdx / jmp rcx; three times mov eax, N / ret; the table, and what is no part of it
    cb::Bytes code{0x48, 0x8B, 0x01, 0x48, 0x8D, 0x15, 0x26, 0, 0, 0, 0x48, 0x63, 0x0C, 0x82, 0x48, 0x01, 0xD1, 0xFF, 0xE1};
    for (const std::uint8_t n : {std::uint8_t{11}, std::uint8_t{22}, std::uint8_t{33}}) code.insert(code.end(), {0xB8, n, 0, 0, 0, 0xC3});
    code.resize(0x30, 0xCC);
    for (const int to : {0x13, 0x19, 0x1F}) code.insert(code.end(), {static_cast<std::uint8_t>(to - 0x30), 0xFF, 0xFF, 0xFF});
    code.insert(code.end(), {0x15, 0, 0, 0x7F, 0x02, 0, 0, 0});
    const auto texts = x64_texts(code, "table\t140001011\t3\nF\t140001000\tpick\t-1\n");
    const std::string& c = texts.at("pick");
    CB_CHECK(dx_has(c, "switch(*param_1)"));
    for (const std::string_view one : {"return 0xb;", "return 0x16;", "return 0x21;"}) CB_CHECK(dx_has(c, one));
    CB_CHECK(!dx_has(c, "jumptable") && !dx_has(c, "UNRECOVERED"));
    if (!dx_has(c, "switch(*param_1)")) std::fputs(c.c_str(), stderr);
});

// A register read only where nothing has put a value in it yet is no argument, where the description says so.
CB_TEST("decompile.decompiler_x64.a_register_known_to_hold_no_argument_is_none", [] {
    // test ecx, ecx / je +5 / mov edx, 5 / mov eax, edx / ret
    const cb::Bytes code{0x85, 0xC9, 0x74, 0x05, 0xBA, 0x05, 0, 0, 0, 0x8B, 0xC2, 0xC3};
    CB_CHECK(dx_has(x64_texts(code, "F\t140001000\tpick\t-1\n").at("pick"), "param_2"));
    const std::string c = x64_texts(code, "F\t140001000\tpick\t-1\nnoargs\t140001000\tRDX,R8\n").at("pick");
    CB_CHECK(dx_has(c, "param_1") && !dx_has(c, "param_2"));
});

// What a caller has in a register its callee never reads is no argument of the call.
CB_TEST("decompile.decompiler_x64.a_call_passes_no_more_than_its_function_reads", [] {
    // push rdi / mov rdi, rcx / mov edx, 7 / mov ecx, 5 / call 140001020 / pop rdi / ret;  140001020: lea eax, [rcx + 1] / ret
    cb::Bytes code{0x57, 0x48, 0x89, 0xCF, 0xBA, 0x07, 0, 0, 0, 0xB9, 0x05, 0, 0, 0, 0xE8, 0x0D, 0, 0, 0, 0x5F, 0xC3};
    code.resize(0x20, 0xCC);
    code.insert(code.end(), {0x8D, 0x41, 0x01, 0xC3});
    const std::string known = "F\t140001000\tasks\t-1\nF\t140001020\tnext\t-1\nargs\t140001020\tECX:4\n";
    CB_CHECK(dx_has(x64_texts(code, known).at("asks"), "next(5,7)"));
    CB_CHECK(dx_has(x64_texts(code, known + "noargs\t140001020\tRDX,R8,R9\n").at("asks"), "next(5)"));
});

// Two calls of one that takes any number of arguments made one at the end, one of them with more on the stack: what it put there is an argument.
CB_TEST("decompile.decompiler_x64.an_argument_put_in_place_on_one_way_only_is_one", [] {
    // sub rsp, 38h / mov edx, 1 / mov r8d, 2 / mov r9d, 3 / test ecx, ecx / je +8 / mov dword [rsp+28h], 2Ah / mov dword [rsp+20h], 7 / call 140001040 / add rsp, 38h / ret;  140001040: ret
    cb::Bytes code{0x48, 0x83, 0xEC, 0x38, 0xBA, 1, 0, 0, 0, 0x41, 0xB8, 2, 0, 0, 0, 0x41, 0xB9, 3, 0, 0, 0, 0x85, 0xC9, 0x74, 0x08, 0xC7, 0x44, 0x24, 0x28, 0x2A, 0, 0, 0, 0xC7, 0x44, 0x24, 0x20, 0x07, 0, 0, 0, 0xE8, 0x12, 0, 0, 0, 0x48, 0x83, 0xC4, 0x38, 0xC3};
    code.resize(0x40, 0xCC);
    code.push_back(0xC3);
    const std::string c = x64_texts(code, "F\t140001000\tasks\t-1\nF\t140001040\tsay\t-1\nP\t140001040\t-\t8:param_1,...\n").at("asks");
    CB_CHECK_EQ(dx_has(c, "0x2a") && dx_has(c, "say(") ? std::string() : c, std::string());
});

// The same switch where the value is known: one entry of the table is read, and the code goes there.
CB_TEST("decompile.decompiler_x64.a_switch_over_a_known_value_goes_to_its_one_case", [] {
    // mov eax, 1 / nop / nop / lea rdx, [140001030] / ... as above
    cb::Bytes code{0xB8, 0x01, 0, 0, 0, 0x90, 0x90, 0x48, 0x8D, 0x15, 0x22, 0, 0, 0, 0x48, 0x63, 0x0C, 0x82, 0x48, 0x01, 0xD1, 0xFF, 0xE1};
    for (const std::uint8_t n : {std::uint8_t{11}, std::uint8_t{22}}) code.insert(code.end(), {0xB8, n, 0, 0, 0, 0xC3});
    code.resize(0x30, 0xCC);
    for (const int to : {0x17, 0x1D}) code.insert(code.end(), {static_cast<std::uint8_t>(to - 0x30), 0xFF, 0xFF, 0xFF});
    const auto texts = x64_texts(code, "table\t140001015\t2\nF\t140001000\tpick\t-1\n");
    const std::string& c = texts.at("pick");
    CB_CHECK(dx_has(c, "return 0x16;") && !dx_has(c, "0xb") && !dx_has(c, "jumptable"));
    if (!dx_has(c, "return 0x16;")) std::fputs(c.c_str(), stderr);
});

// `test ecx, ecx / jns stub`: a system call's stub reached by a conditional jump is called, and its number and arguments are its own. Followed as the function's
// own code it was `syscall(); return 0x2c;`.
CB_TEST("decompile.decompiler_x64.a_conditional_jump_to_another_function_is_a_call_and_a_return", [] {
    // test ecx, ecx / jns 140001010 / mov eax, 5 / ret;  140001010: mov r10, rcx / mov eax, 2Ch / syscall / ret
    cb::Bytes code{0x85, 0xC9, 0x79, 0x0C, 0xB8, 0x05, 0x00, 0x00, 0x00, 0xC3};
    code.resize(0x10, 0xCC);
    code.insert(code.end(), {0x49, 0x89, 0xCA, 0xB8, 0x2C, 0x00, 0x00, 0x00, 0x0F, 0x05, 0xC3});
    const std::string text = x64_texts(code, "F\t140001000\tasks\t-1\nF\t140001010\tstub\t-1\n").at("asks");
    CB_CHECK_EQ(dx_has(text, "stub(") && dx_has(text, "return 5;") && !dx_has(text, "syscall") ? std::string() : text, std::string());
});

// The bits of a floating-point number as a whole number are no conversion.
CB_TEST("decompile.decompiler_x64.the_bits_of_a_double_are_not_its_value", [] {
    // movq rax, xmm0 / shr rax, 3Fh / ret
    const cb::Bytes code{0x66, 0x48, 0x0F, 0x7E, 0xC0, 0x48, 0xC1, 0xE8, 0x3F, 0xC3};
    const std::string text = x64_texts(code, "F\t140001000\tsign\t-1\n").at("sign");
    CB_CHECK_EQ(!dx_has(text, "float8 param_1") || dx_has(text, "(uint8)param_1") || dx_has(text, "(int8)param_1") ? text : std::string(), std::string());
});

// Two numbers read through a pointer and then stored in globals: both are read first, for the pointer may be the globals' own address.
CB_TEST("decompile.decompiler_x64.what_is_read_before_a_global_is_written_is_read_before_it", [] {
    // mov rax, [rcx] / mov rdx, [rcx+8] / mov [140002000], rax / mov [140002008], rdx / ret
    const cb::Bytes code{0x48, 0x8B, 0x01, 0x48, 0x8B, 0x51, 0x08, 0x48, 0x89, 0x05, 0xF2, 0x0F, 0x00, 0x00, 0x48, 0x89, 0x15, 0xF3, 0x0F, 0x00, 0x00, 0xC3};
    const std::string text = x64_texts(code, "F\t140001000\tcopies\t-1\n").at("copies");
    const std::size_t first = text.find("param_1->f_0"), second = text.find("param_1->f_8"), stored = text.find("Ram00000001400020");
    // (the last read may go to its global at once)
    CB_CHECK_EQ(stored != std::string::npos && std::min(first, second) < stored && std::max(first, second) < text.find('\n', stored) ? std::string() : text, std::string());
});

CB_TEST("decompile.decompiler_x64.ports_are_read_and_written_by_the_compilers_names", [] {
    // mov edx, 0CF8h / mov eax, ecx / out dx, eax / mov edx, 60h / in al, dx / movzx eax, al / ret
    const cb::Bytes code{0xBA, 0xF8, 0x0C, 0x00, 0x00, 0x89, 0xC8, 0xEF, 0xBA, 0x60, 0x00, 0x00, 0x00, 0xEC, 0x0F, 0xB6, 0xC0, 0xC3};
    const std::string text = x64_texts(code, "F\t140001000\tports\t-1\n").at("ports");
    CB_CHECK_EQ(dx_has(text, "__outdword(") && dx_has(text, "__inbyte(") ? std::string() : text, std::string());
});

// `pslld xmm0, 1Fh / psrad xmm0, 1Fh`: a 32-bit part of the register is shifted as the signed number it is.
CB_TEST("decompile.decompiler_x64.a_part_of_a_vector_register_is_signed_where_it_is_shifted_so", [] {
    // movd xmm0, ecx / pshuflw xmm0, xmm0, 0 / pshufd xmm0, xmm0, 0 / punpcklwd xmm0, xmm0 / pslld xmm0, 1Fh / psrad xmm0, 1Fh / movdqu [rdx], xmm0 / ret
    const cb::Bytes code{0x66, 0x0F, 0x6E, 0xC1, 0xF2, 0x0F, 0x70, 0xC0, 0x00, 0x66, 0x0F, 0x70, 0xC0, 0x00, 0x66, 0x0F, 0x61, 0xC0,
                         0x66, 0x0F, 0x72, 0xF0, 0x1F, 0x66, 0x0F, 0x72, 0xE0, 0x1F, 0xF3, 0x0F, 0x7F, 0x02, 0xC3};
    const std::string text = x64_texts(code, "F\t140001000\tmasks\t-1\n").at("masks");
    static const std::regex unsigned_shift(R"(\((?:\(uint4\))?\w+\._\d+_4_ << 0x1f\) >> 0x1f)");
    CB_CHECK_EQ(dx_has(text, ">> 0x1f") && !std::regex_search(text, unsigned_shift) ? std::string() : text, std::string());
});

// A number in XMM0 is the function's argument, also where the whole register is cleared and stored later on.
CB_TEST("decompile.decompiler_x64.a_number_in_a_register_cleared_later_is_an_argument", [] {
    // movq rax, xmm0 / mov [rcx+10h], rax / pxor xmm0, xmm0 / movdqu [rcx], xmm0 / ret
    const cb::Bytes code{0x66, 0x48, 0x0F, 0x7E, 0xC0, 0x48, 0x89, 0x41, 0x10, 0x66, 0x0F, 0xEF, 0xC0, 0xF3, 0x0F, 0x7F, 0x01, 0xC3};
    const std::string text = x64_texts(code, "F\t140001000\tbits\t-1\nargs\t140001000\tXMM0_Qa:8,RCX:8\n").at("bits");
    CB_CHECK_EQ(dx_has(text, "in_XMM0") || !dx_has(text, "float8 param_") ? text : std::string(), std::string());
});
