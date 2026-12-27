// Tests of CodeBreaker's own Swift compiler as a whole (build/swift_program.hpp): programs built with it alone and run. The programs the
// Swift back end writes are run by translate.swift_l2.every_program_behaves_as_the_reference.
#include "build/swift_program.hpp"

#include <chrono>
#include <filesystem>
#include <format>
#include <string>
#include <system_error>

#include "core/bytes.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/testing.hpp"

namespace {

namespace own_swift = cb::build::swift;

struct SwiftTestFolder {
    std::filesystem::path path;
    SwiftTestFolder() : path(std::filesystem::temp_directory_path() / std::format("cb-swift-{}", std::chrono::steady_clock::now().time_since_epoch().count())) { cb::fs::make_dirs(path); }
    ~SwiftTestFolder() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);   // (made above, by this test alone)
    }
    SwiftTestFolder(const SwiftTestFolder&) = delete;
    SwiftTestFolder& operator=(const SwiftTestFolder&) = delete;
};

struct SwiftRan {
    std::string out, err;
    std::uint32_t exit = 0;
};

// Built, run, and asked whether it let go of everything it made (exit code 4: it did not).
SwiftRan swift_run(const std::string& text, const std::string& name) {
    const SwiftTestFolder folder;
    const std::filesystem::path exe = folder.path / name;
    const own_swift::Built b = own_swift::build({{text, "main.swift"}}, exe, {.drop_globals = true});
    if (!b.ok) return {.err = b.log, .exit = 999};
    cb::process::ProcessSpec spec;
    spec.argv = {cb::fs::to_text(exe)};
    spec.env["CB_SWIFT_LEAKS"] = "1";
    spec.timeout = std::chrono::seconds(30);
    const cb::process::ProcessResult r = cb::process::run(spec);
    return {std::string(cb::as_text(r.out)), std::string(cb::as_text(r.err)), static_cast<std::uint32_t>(r.exit_code)};
}
std::string swift_data(const char* name) { return cb::fs::read_text(cb::testing::data_path(std::string("translate/testdata/swift/") + name)); }

}  // namespace

CB_TEST("build.swift_program.everyday_swift_runs_and_lets_go_of_all_it_made", [] {
    if (!own_swift::runs_here()) throw cb::testing::Skipped("what the Swift compiler builds runs on Windows");
    for (const std::string name : {"Everyday", "Ordinary", "Protocols", "Calculator", "Classes", "Words", "Grid", "Common", "Wrappers", "Reader", "Animals", "Functions", "Values", "Operators"}) {
        const SwiftRan r = swift_run(swift_data((name + ".swift.txt").c_str()), name + ".exe");
        CB_CHECK_EQ(name + ": " + r.err, name + ": ");
        CB_CHECK_EQ(r.exit, 0u);
        CB_CHECK_EQ(r.out, swift_data((name + ".expected.txt").c_str()));
    }
});

// Windows takes a program of this name for an installer, and refuses to start it, unless its manifest says otherwise.
CB_TEST("build.swift_program.a_program_named_as_an_installer_starts", [] {
    if (!own_swift::runs_here()) throw cb::testing::Skipped("what the Swift compiler builds runs on Windows");
    const SwiftRan r = swift_run("print(\"on\", 1 + 1)\n", "setup update patch.exe");
    CB_CHECK_EQ(r.err, "");
    CB_CHECK_EQ(r.out, "on 2\n");
});

CB_TEST("build.swift_program.a_trap_stops_the_program_and_says_why", [] {
    if (!own_swift::runs_here()) throw cb::testing::Skipped("what the Swift compiler builds runs on Windows");
    const SwiftRan r = swift_run("let a = [1, 2]\nprint(\"before\")\nprint(a[a.count])\n", "trap.exe");
    CB_CHECK_EQ(r.out, "before\n");
    CB_CHECK_EQ(r.exit, 0xC000001Du);
    CB_CHECK(r.err.find("Fatal error: ") != std::string::npos);
});

CB_TEST("build.swift_program.what_is_wrong_is_said_with_its_place", [] {
    if (!own_swift::available()) throw cb::testing::Skipped("no C compiler and linker in this build");
    const SwiftTestFolder folder;
    const own_swift::Built b = own_swift::build({{"let n: Int = 1\nprint(n + missing)\n", "main.swift"}}, folder.path / "wrong.exe");
    CB_CHECK(!b.ok);
    CB_CHECK(b.log.starts_with("main.swift:2:"));
    CB_CHECK(b.log.find("missing") != std::string::npos);
    CB_CHECK(!std::filesystem::exists(folder.path / "wrong.exe"));
});
