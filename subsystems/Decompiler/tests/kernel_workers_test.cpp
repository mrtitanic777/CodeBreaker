// kernel_workers: a worker writes what decompiler.exe writes, again when it is asked again, and a processor the kernel in this process is
// not asked about.
#include "decompile/kernel_workers.hpp"

#include <format>
#include <vector>

#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/testing.hpp"

namespace {

namespace stdfs = std::filesystem;
namespace kw = cb::decompile::kernel_workers;

}  // namespace

CB_TEST("decompile.kernel_workers.a_worker_writes_what_the_program_writes", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    const std::optional<stdfs::path> worker = kw::worker_for(program);
    const stdfs::path languages = stdfs::path(CB_SOURCE_DIR).parent_path() / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(program) || !worker || !stdfs::exists(languages)) throw cb::testing::Skipped("needs the decompiler, Worker.exe and the language files");
    const cb::fs::ScopedTempDir dir("kernel_workers");
    const stdfs::path description = dir.path() / "description.txt";
    const auto check = [&](const std::string& arch, const cb::Bytes& code, std::vector<kw::Va> at, const std::string& functions) {
        cb::fs::write_file(dir.path() / "code.bin", code);
        cb::fs::write_text(description, "arch\t" + arch + "\nbytes\t401000\t" + cb::fs::to_text(dir.path() / "code.bin") + "\t0\t" + std::format("{:x}", code.size()) + "\n" + functions);
        cb::process::ProcessSpec spec;
        spec.argv = {cb::fs::to_text(program), cb::fs::to_text(description)};
        spec.env["CB_LANGUAGES"] = cb::fs::to_text(languages);
        std::string by_program(cb::as_text(cb::process::run(spec).out));
        std::erase(by_program, '\r');
        for (int again = 0; again < 2; ++again) {
            std::size_t told = 0;
            const std::optional<kw::Made> made = kw::decompile(*worker, languages, {.description = description}, at, [&] { ++told; });
            CB_CHECK(made.has_value() && made->whole && made->notes.empty());
            CB_CHECK_EQ(made->text, by_program);
            CB_CHECK_EQ(told, at.size());
            if (again == 0) kw::end_idle();   // (the next request starts another)
        }
    };
    // mov eax,[esp+4] / add eax,[esp+8] / ret; and the same with sub: described the second first
    check("x86:LE:32:default:windows", {0x8B, 0x44, 0x24, 0x04, 0x03, 0x44, 0x24, 0x08, 0xC3, 0x8B, 0x44, 0x24, 0x04, 0x2B, 0x44, 0x24, 0x08, 0xC3},
          {0x401000, 0x401009}, "F\t401009\tsubtract\t0\nF\t401000\tsum\t0\n");
    // add r3,r3,r4 / blr
    check("PowerPC:BE:32:default:default", {0x7C, 0x63, 0x22, 0x14, 0x4E, 0x80, 0x00, 0x20}, {0x401000}, "F\t401000\tsum\t0\n");
    cb::fs::write_text(description, "nonsense\n");
    CB_CHECK(!kw::decompile(*worker, languages, {.description = description}, std::vector<kw::Va>{0x401000}, {}));
});
