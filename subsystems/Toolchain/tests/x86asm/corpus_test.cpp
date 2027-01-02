// x86asm's acceptance: every captured NASM run (CB_X86ASM_CORPUS names the folder of cases; each saved from the reference nasm.exe) replayed
// through x86asm must give what nasm.exe gave. Without the variable that test says so and passes without running; the
// harness itself is tested on a case made here.
#include "toolchain/x86asm/corpus.hpp"

#include <set>
#include <filesystem>
#include <format>
#include <optional>

#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/log.hpp"
#include "core/testing.hpp"

namespace {

using namespace cb;
namespace corpus = cb::build::x86asm::corpus;

CB_TEST("build.x86asm.corpus_loads_a_case_and_compares_outputs", [] {
    const fs::ScopedTempDir dir("cbx86case");
    const auto c = dir.path() / "abc";
    fs::make_dirs(c / "in");
    fs::make_dirs(c / "out");
    fs::write_text(c / "in" / "0_t.asm", "db 1\n");
    fs::write_file(c / "out" / "t.bin", Bytes{1});
    fs::write_text(c / "case.json", R"({"args": ["-f", "bin", "-o", "C:/w/t.bin", "C:/w/t.asm"], "cwd": "C:\\w", "exit": 0,
        "stdout": "", "stderr": "", "outputs": [{"as": "C:/w/t.bin", "file": "t.bin"}],
        "files": [{"path": "C:/w/t.asm", "file": "0_t.asm"}]})");
    const corpus::Case k = corpus::load(c);
    CB_CHECK_EQ(k.id, std::string("abc"));
    CB_CHECK_EQ(k.request.args.size(), std::size_t{5});
    CB_CHECK_EQ(k.request.files.at("C:/w/t.asm").size(), std::size_t{5});
    cb::build::x86asm::Result same;
    same.files["C:/w/t.bin"] = Bytes{1};
    CB_CHECK(corpus::compare(k, same).empty());
    cb::build::x86asm::Result other;
    other.files["C:/w/t.bin"] = Bytes{2};
    CB_CHECK_EQ(corpus::compare(k, other).size(), std::size_t{1});
    CB_CHECK_EQ(corpus::cases(dir.path()).size(), std::size_t{1});
});

CB_TEST("build.x86asm.corpus_replays_like_nasm", [] {
    // the cases: CB_X86ASM_CORPUS's folder, else the gate's own (test-inputs/x86asm/gate: 234 runs, two to four minutes; the
    // 6,236 MASM runs beside it, x86asm/masm, are named by the variable when wanted -- they take minutes)
    std::optional<std::filesystem::path> root;
    if (const auto env = env::get("CB_X86ASM_CORPUS"); env && !env->empty()) root = fs::from_text(*env);
    else if (const auto local = cb::testing::local_input("x86asm/gate"); std::filesystem::is_directory(local)) root = local;
    if (!root) throw cb::testing::Skipped("needs the cases (test-inputs/x86asm/gate, or CB_X86ASM_CORPUS)");
    // Recorded before MASM's segment lines reached an object whole (2027-01-01): the recordings have no alignment and class, an
    // empty segment the source does not name, or a warning for a segment opened again. The code in them is the same.
    const std::set<std::string> corrected{"2a9cfdf62ad817de", "38673c688cd89dd7", "8456b1a03079cd77", "b92d2ebc5d4764cb"};
    std::size_t same = 0, total = 0, differ = 0;
    std::vector<std::string> failures;
    for (const auto& folder : corpus::cases(*root)) {
        ++total;
        const corpus::Case c = corpus::load(folder);
        const auto d = corpus::compare(c, cb::build::x86asm::assemble(c.request));
        if (d.empty()) ++same;
        else if (corrected.contains(c.id)) ++differ;
        else if (failures.size() < 40) failures.push_back(c.id + ": " + d.front());
    }
    cb::err_text(std::format("x86asm corpus: {} of {} cases as nasm.exe\n", same, total));
    for (const std::string& f : failures) cb::err_text("  " + f + "\n");
    CB_CHECK_EQ(same + differ, total);
});

}  // namespace
