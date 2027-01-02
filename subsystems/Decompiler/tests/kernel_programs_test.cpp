// kernel_programs: the kernel writes a few functions as decompiler.exe does, whichever is asked first, and says when it is not for it.
#include "decompile/kernel_programs.hpp"

#include <format>
#include <vector>

#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/testing.hpp"

namespace {

namespace stdfs = std::filesystem;
namespace kp = cb::decompile::kernel_programs;

stdfs::path decompiler_program() {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    return program;
}

std::string without_returns(std::string text) {
    std::erase(text, '\r');
    return text;
}

}  // namespace

CB_TEST("decompile.kernel_programs.a_few_functions_are_written_as_the_program_writes_them", [] {
    const stdfs::path program = decompiler_program();
    const stdfs::path languages = stdfs::path(CB_SOURCE_DIR).parent_path() / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(languages)) throw cb::testing::Skipped("needs the checkout's language files");
    const cb::fs::ScopedTempDir dir("kernel_programs");
    // counter += [esp+4], twice over, the second a byte of it: both touch one global. mov eax,[esp+4] / add [403000h],eax / ret; mov al,[403000h] / ret
    const cb::Bytes code = {0x8B, 0x44, 0x24, 0x04, 0x01, 0x05, 0x00, 0x30, 0x40, 0x00, 0xC3, 0xA0, 0x00, 0x30, 0x40, 0x00, 0xC3};
    cb::fs::write_file(dir.path() / "code.bin", code);
    const std::string description = "arch\tx86:LE:32:default:windows\nbytes\t401000\t" + cb::fs::to_text(dir.path() / "code.bin") +
                                    "\t0\t11\nF\t401000\tadd\t0\nF\t40100b\tlow\t0\n";
    cb::fs::write_text(dir.path() / "description.txt", description);
    const std::optional<stdfs::path> core = kp::kernel_for(program, description);
    CB_CHECK(core.has_value());
    const auto by_program = [&](std::vector<std::string> at) {
        cb::process::ProcessSpec spec;
        spec.argv = {cb::fs::to_text(program), cb::fs::to_text(dir.path() / "description.txt"), "--at"};
        spec.argv.insert(spec.argv.end(), at.begin(), at.end());
        spec.env["CB_LANGUAGES"] = cb::fs::to_text(languages);
        return without_returns(std::string(cb::as_text(cb::process::run(spec).out)));
    };
    std::size_t told = 0;
    const auto by_kernel = [&](std::vector<kp::Va> at) {
        return kp::decompile(*core, languages, {.key = "test", .description = description}, at, [&](std::size_t) { ++told; }).value_or("the kernel did not say");
    };
    CB_CHECK_EQ(by_kernel({0x40100b}), by_program({"40100b"}));
    CB_CHECK_EQ(by_kernel({0x401000}), by_program({"401000"}));
    CB_CHECK_EQ(by_kernel({0x40100b, 0x401000}), by_program({"401000", "40100b"}));
    CB_CHECK_EQ(told, std::size_t{4});
});

// A register points at the table's rows, and is used again for the row's offset: the table is added to it and is no index of it (OLEAUT32's
// GetInsensitiveCompTbl was `p[0x1ffcd15c]`, the address divided by four, which no program linked elsewhere could put right).
CB_TEST("decompile.kernel_programs.a_table_added_to_its_index_keeps_its_address", [] {
    const stdfs::path program = decompiler_program();
    const stdfs::path languages = stdfs::path(CB_SOURCE_DIR).parent_path() / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(languages)) throw cb::testing::Skipped("needs the checkout's language files");
    const cb::fs::ScopedTempDir dir("kernel_programs");
    const cb::Bytes code = {0x8B, 0x54, 0x24, 0x04,                                          // mov edx,[esp+4]
                            0x33, 0xC9,                                                      // xor ecx,ecx
                            0xB8, 0x00, 0x30, 0x40, 0x00,                                    // mov eax,403000h
                            0x39, 0x10,                                                      // next: cmp [eax],edx
                            0x74, 0x0C,                                                      // je found
                            0x83, 0xC0, 0x0C,                                                // add eax,12
                            0x41,                                                            // inc ecx
                            0x3D, 0xE0, 0x31, 0x40, 0x00,                                    // cmp eax,4031E0h
                            0x72, 0xF1,                                                      // jb next
                            0xC3,                                                            // ret
                            0x8D, 0x04, 0x49,                                                // found: lea eax,[ecx+ecx*2]
                            0xC1, 0xE0, 0x02,                                                // shl eax,2
                            0xC7, 0x80, 0x00, 0x30, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00,      // mov dword [eax+403000h],0
                            0xC7, 0x80, 0x04, 0x30, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00,      // mov dword [eax+403004h],0
                            0xC3};                                                           // ret
    cb::fs::write_file(dir.path() / "code.bin", code);
    cb::fs::write_file(dir.path() / "data.bin", cb::Bytes(0x1E0, 1));
    const std::string description = "arch\tx86:LE:32:default:windows\nbytes\t401000\t" + cb::fs::to_text(dir.path() / "code.bin") + "\t0\t" + std::format("{:x}", code.size()) +
                                    "\nbytes\t403000\t" + cb::fs::to_text(dir.path() / "data.bin") + "\t0\t1e0\nF\t401000\tforget\t0\n";
    cb::fs::write_text(dir.path() / "description.txt", description);
    const std::optional<stdfs::path> core = kp::kernel_for(program, description);
    CB_CHECK(core.has_value());
    const std::string c = kp::decompile(*core, languages, {.key = "table", .description = description}, std::vector<kp::Va>{0x401000}, [](std::size_t) {}).value_or("");
    CB_CHECK(c.find("forget") != std::string::npos);
    CB_CHECK(c.find("0x100c") == std::string::npos);   // 403000h / 4
    CB_CHECK(c.find("403004") != std::string::npos);
});

CB_TEST("decompile.kernel_programs.what_the_kernel_is_not_asked", [] {
    const stdfs::path program = decompiler_program();
    const std::string x86 = "arch\tx86:LE:32:default:windows\n";
    CB_CHECK(kp::kernel_for(program, x86).has_value());
    CB_CHECK(!kp::kernel_for(program, "arch\tPowerPC:BE:64:Xenon:homed\n"));
    CB_CHECK(!kp::kernel_for(program.parent_path() / "another.exe", x86));
    CB_CHECK(!kp::kernel_for(program.parent_path() / "nowhere" / program.filename(), x86));
    for (const char* setting : {"CB_DECOMPILER_PROCESS", "CB_MEMORY_MB"}) {
        const cb::fs::ScopedEnv set(setting, "1");
        CB_CHECK(!kp::kernel_for(program, x86));
    }
});

CB_TEST("decompile.kernel_programs.a_negative_long_of_16_bit_code_is_written_as_a_long", [] {
    const stdfs::path program = decompiler_program();
    const stdfs::path languages = stdfs::path(CB_SOURCE_DIR).parent_path() / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(languages)) throw cb::testing::Skipped("needs the checkout's language files");
    const cb::fs::ScopedTempDir dir("kernel_programs");
    // push bp / mov bp,sp / les bx,[bp+4] / cmp dword ptr es:[bx],0FFFF8000h / jl +4 / xor ax,ax / jmp +3 / mov ax,1 / pop bp / ret
    const cb::Bytes code = {0x55, 0x8B, 0xEC, 0xC4, 0x5E, 0x04, 0x66, 0x26, 0x81, 0x3F, 0x00, 0x80, 0xFF, 0xFF,
                            0x7C, 0x04, 0x33, 0xC0, 0xEB, 0x03, 0xB8, 0x01, 0x00, 0x5D, 0xC3};
    cb::fs::write_file(dir.path() / "code.bin", code);
    cb::fs::write_text(dir.path() / "description.txt", "arch\tx86:LE:16:Protected Mode:default\nbytes\t10000000\t" + cb::fs::to_text(dir.path() / "code.bin") +
                                                           "\t0\t19\nF\t10000000\tlow\t0\n");
    cb::process::ProcessSpec spec;
    spec.argv = {cb::fs::to_text(program), cb::fs::to_text(dir.path() / "description.txt"), "--at", "10000000"};
    spec.env["CB_LANGUAGES"] = cb::fs::to_text(languages);
    const std::string text(cb::as_text(cb::process::run(spec).out));
    // (without its L a 16-bit compiler reads 0x8000 as unsigned, and minus that is 32768)
    CB_CHECK(text.find("-0x8000L") != std::string::npos || text.find("-0x8001L") != std::string::npos);
});

// TAPI's 9:0082 has `iVar14 - 0x18U >> 2` of a signed long: 18h is an int without a sign there, which becomes a long, and the shift kept the sign.
CB_TEST("decompile.kernel_programs.an_unsigned_long_of_16_bit_code_is_written_as_a_long", [] {
    const stdfs::path program = decompiler_program();
    const stdfs::path languages = stdfs::path(CB_SOURCE_DIR).parent_path() / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(languages)) throw cb::testing::Skipped("needs the checkout's language files");
    const cb::fs::ScopedTempDir dir("kernel_programs");
    // push bp / mov bp,sp / les bx,[bp+8] / cmp dword ptr [bp+4],0 / jl out / mov eax,[bp+4] / sub eax,18h / shr eax,2 / mov es:[bx],eax / out: pop bp / ret
    const cb::Bytes code = {0x55, 0x8B, 0xEC, 0xC4, 0x5E, 0x08, 0x66, 0x83, 0x7E, 0x04, 0x00, 0x7C, 0x10, 0x66, 0x8B, 0x46, 0x04, 0x66, 0x83, 0xE8, 0x18,
                            0x66, 0xC1, 0xE8, 0x02, 0x66, 0x26, 0x89, 0x07, 0x5D, 0xC3};
    cb::fs::write_file(dir.path() / "code.bin", code);
    cb::fs::write_text(dir.path() / "description.txt", "arch\tx86:LE:16:Protected Mode:default\nbytes\t10000000\t" + cb::fs::to_text(dir.path() / "code.bin") +
                                                           std::format("\t0\t{:x}\nF\t10000000\tlow\t0\n", code.size()));
    cb::process::ProcessSpec spec;
    spec.argv = {cb::fs::to_text(program), cb::fs::to_text(dir.path() / "description.txt"), "--at", "10000000"};
    spec.env["CB_LANGUAGES"] = cb::fs::to_text(languages);
    const std::string text(cb::as_text(cb::process::run(spec).out));
    CB_CHECK(text.find("0x18UL >> 2") != std::string::npos);
});
