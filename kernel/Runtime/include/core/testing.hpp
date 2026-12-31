// core/testing.hpp -- the in-tree test framework (no download, ~200 lines).
//
// A test is registered by CB_TEST("area.module.case", [] { ... }); every `<name>_test.cpp` is linked into the one
// `cb_tests` executable, which runs them all (or those whose name contains `--filter`). Checks do not abort the
// test: a failed CB_CHECK records the location and the test continues, so one run shows every failure.
//
//   CB_CHECK(cond)                    CB_CHECK_EQ(actual, expected)     CB_CHECK_NE(a, b)
//   CB_CHECK_THROWS_AS(Type, expr)    CB_CHECK_THROWS(expr)             CB_CHECK_NOTHROW(expr)
//
// cb_tests options: --filter <substring>  --list  --xml <file>  (exit code 0 if every test passed).
// See docs/development/cpp-guide.md, section 14.
#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <format>
#include <functional>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

#include "core/sys.hpp"

namespace cb::testing {

struct Failure {
    std::string file;
    int line = 0;
    std::string message;
};

using TestFn = std::function<void()>;

// Registers a test at static-initialisation time (what CB_TEST expands to).
struct Registrar {
    Registrar(const char* name, TestFn fn);
    Registrar(const char* name, const char* file, TestFn fn);   // CB_TEST: the source file, so `cb_tests --area` can pick an area's tests
};

// Record a failed check against the running test.
void record_failure(const char* file, int line, std::string message);
// Count a check (for the summary).
void count_check();

// The directory holding test data files for the module under test: <source>/src. Test inputs live in
// `testdata/` folders next to the `_test.cpp` that uses them; `data_path("formats/testdata/x.bin")`. For a file of another company
// that the repository does not hold (tools/tests/kept_outside.txt) and this machine does not have either, it throws Skipped.
std::filesystem::path data_path(std::string_view relative);
// (Migration) The folders that hold the old src/'s folders now, one per component (cmake/Map.json).
std::vector<std::filesystem::path> migrated_source_roots();
// (Migration) A file of a component named as it was under the old src/ ("decompile/x86.cpp").
std::string migrated_area_relative(const std::filesystem::path& file);
// (Migration) The same for a path relative to the repository, with forward slashes ("subsystems/Decompiler/src/x86.cpp" ->
// "decompile/x86.cpp"); a path that is in no component comes back as it is.
std::string migrated_name(const std::string& rel);

// Why a test did not run.
enum class SkipKind : std::uint8_t {
    Missing,   // something it needs (a corpus, a tool, a file of another company) is not on this machine: `cb_tests --strict` fails it
    OptIn,     // a proof or a bench that runs only when asked: an environment variable names its input
};

// Thrown by a test that cannot run here: the test is counted as skipped, not failed, and the reason is printed. The summary counts
// skips by kind.
struct Skipped : std::runtime_error {
    explicit Skipped(const std::string& reason, SkipKind kind = SkipKind::Missing) : std::runtime_error(reason), kind(kind) {}
    SkipKind kind;
};

// The value of `variable`, for a proof or bench that runs only when asked; when it is unset or empty the test is skipped (OptIn),
// saying what to set: `const std::string corpus = opt_in("CB_M68K_CORPUS", "a folder of 68000 programs");`.
std::string opt_in(std::string_view variable, std::string_view what);

// `path` when it exists; otherwise the test is skipped as Missing, naming it and `what` it is.
std::filesystem::path require(const std::filesystem::path& path, std::string_view what);

// For a test that compares with Unicorn, or runs what only it has: skipped as Missing where CodeBreaker's own machines answer in its place (core/unicorn_api.hpp).
void require_unicorn();

// CB_REQUIRE_INPUTS lists what the machine running the tests must have, as comma-separated phrases that appear in a skip's reason
// ("a JDK", "the .NET SDK"; the reason is what the test passed to Skipped or require, "needs <phrase>"). A test skipped as Missing
// for a listed phrase (case does not matter) fails instead. Continuous integration lists what it provides (.github/workflows/build.yml),
// so that a tool or corpus that went missing there is a failure and not a skip. `required_inputs` splits the list; `skip_is_required`
// says whether a skip's reason names a listed phrase.
std::vector<std::string> required_inputs(const std::string& list);
bool skip_is_required(const std::string& reason, const std::vector<std::string>& required);

// Whether `relative` (a path in the repository, "drivers/Formats/tests/testdata/lz32.dll") names a file kept outside it
// (tools/tests/kept_outside.txt), and so may be missing.
bool kept_outside(std::string_view relative);

// A text golden to compare `actual` with. With the environment variable CB_REGOLD set, `actual` is written to `golden` first (after a
// deliberate change to what is generated; review the diff), so the comparison that follows passes.
std::string regold_golden(const std::filesystem::path& golden, const std::string& actual);

// Whether CB_REGOLD is set: a test that rewrites its expected files from what it makes now (after a deliberate change; review the diff).
bool regold_requested();

// A writer golden: the file `source/testdata/writers/<name>`, read with its line ends as LF.
std::string writer_golden(std::string_view name);
// Checks `actual` against the writer golden `name`, recording a failure when they differ. With CB_REGOLD set the file is written from
// `actual` first, to be read through before it is checked in.
void check_writer_golden(std::string_view name, const std::string& actual);

// Inputs that are not in the repository (retail binaries, other checkouts): used where they exist, skipped where
// they do not. `local_input("cab/MINI.CAB")`: <checkout>/test-inputs/cab/MINI.CAB, the git-ignored folder
// for copyrighted test inputs. `beside_checkout("Windows95")`: a checkout next to this one (<checkout>/../Windows95).
std::filesystem::path local_input(std::string_view relative);

// A test of something that is Windows by nature (a `.cmd` or `.bat` fake tool, PowerShell, a drive-lettered path the code
// under test must keep, a Windows exit code) begins with CB_WINDOWS_ONLY("why"): elsewhere it says so on stderr and passes
// without running. (It stands in for a test that cannot run there, not for a test that fails.)
bool windows_only(std::string_view reason);

// A stand-in for a tool: a small script the code under test runs in its place. `name` has no extension; on Windows `cmd` is written to
// <name>.cmd, elsewhere `shell` (for /bin/sh, without its first line) to <name>, made to run. Gives back the file written.
std::filesystem::path write_stand_in(const std::filesystem::path& name, std::string_view cmd, std::string_view shell);

// An absolute path that exists nowhere, spelled with forward slashes, for a test that needs a path of that shape and no
// more: rooted("work/state") is "C:/work/state" on Windows and "/work/state" elsewhere.
std::string rooted(std::string_view relative);
#define CB_WINDOWS_ONLY(reason)                          \
    do {                                                 \
        if (::cb::testing::windows_only(reason)) return; \
    } while (false)
std::filesystem::path beside_checkout(std::string_view relative);
// A file of the configured corpus: CB_CORPUS, else the "corpus" that <checkout>/settings.json's work folder names in its
// codebreaker.json (relative to it). Empty when none is configured. `work_corpus("setup/media/boot.img")`.
std::filesystem::path work_corpus(std::string_view relative);

// Captures what the code under test writes to stdout and stderr (through cb::out/cb::err/cb::log or the C
// runtime's handles) for the life of the object; the originals are restored afterwards.
class CapturedStd {
public:
    CapturedStd();
    CapturedStd(const CapturedStd&) = delete;
    CapturedStd& operator=(const CapturedStd&) = delete;
    ~CapturedStd();
    std::string out();   // everything written to stdout so far (flushes cb::out's buffer first)
    std::string err();

private:
    std::filesystem::path dir_;
    std::unique_ptr<sys::StreamRedirect> out_, err_;
};

// Run the registered tests; returns the process exit code. `main` of cb_tests calls this.
int run_all(int argc, char** argv);

// The checkout whose test files local_input and the others give; the test program says it before run_all.
void set_repository(std::filesystem::path folder);

// Render a value for a failure message: formattable types with std::format, enums and bytes as integers,
// anything else as "<value>".
template <class T>
std::string show(const T& v) {
    if constexpr (std::is_enum_v<T>) {
        return std::to_string(static_cast<long long>(v));
    } else if constexpr (requires { std::format("{}", v); }) {
        return std::format("{}", v);
    } else if constexpr (requires { std::string_view(v); }) {
        return std::string(std::string_view(v));
    } else {
        return "<value>";
    }
}

template <class A, class B>
bool equal(const A& a, const B& b) {
    return a == b;
}

// CB_CHECK_EQ's comparison, as a call so that the temporaries the two sides make (a Bytes whose view the actual is) live until it has
// compared and shown them: a copy of a view made before the call would outlive what it looks at.
template <class A, class B>
void check_eq(const char* file, int line, const char* actual_text, const char* expected_text, const A& a, const B& e) {
    if (!equal(a, e))
        record_failure(file, line, std::format("CB_CHECK_EQ failed: {} == {}\n    actual:   {}\n    expected: {}", actual_text, expected_text, show(a), show(e)));
}

}  // namespace cb::testing

#define CB_TEST_CAT2_(a, b) a##b
#define CB_TEST_CAT_(a, b) CB_TEST_CAT2_(a, b)

// (variadic: a lambda body may contain commas outside parentheses, e.g. in a braced initialiser)
#define CB_TEST(name, ...) \
    static ::cb::testing::Registrar CB_TEST_CAT_(cb_test_registrar_, __COUNTER__)(name, __FILE__, __VA_ARGS__)

#define CB_CHECK(...)                                                                               \
    do {                                                                                            \
        ::cb::testing::count_check();                                                               \
        if (!(__VA_ARGS__))                                                                         \
            ::cb::testing::record_failure(__FILE__, __LINE__, "CB_CHECK failed: " #__VA_ARGS__);    \
    } while (false)

#define CB_CHECK_EQ(actual, expected)                                                            \
    do {                                                                                            \
        ::cb::testing::count_check();                                                             \
        ::cb::testing::check_eq(__FILE__, __LINE__, #actual, #expected, (actual), (expected));      \
    } while (false)

#define CB_CHECK_NE(a, b)                                                                           \
    do {                                                                                            \
        ::cb::testing::count_check();                                                               \
        if (::cb::testing::equal((a), (b)))                                                         \
            ::cb::testing::record_failure(__FILE__, __LINE__, "CB_CHECK_NE failed: " #a " != " #b); \
    } while (false)

// The expression may be any statement-like code (a call, a `throw`, another macro); it is run once.
#define CB_CHECK_THROWS_AS(Type, ...)                                                               \
    do {                                                                                            \
        ::cb::testing::count_check();                                                               \
        try {                                                                                       \
            __VA_ARGS__;                                                                            \
            ::cb::testing::record_failure(__FILE__, __LINE__, "expected " #Type " from: " #__VA_ARGS__); \
        } catch (const ::cb::testing::Skipped&) {                                                   \
            throw; /* the test cannot run here: it is skipped, whatever it expected */              \
        } catch (const Type&) {                                                                     \
        } catch (const std::exception& cb_ex_) {                                                    \
            ::cb::testing::record_failure(__FILE__, __LINE__,                                       \
                std::string("expected " #Type " from: " #__VA_ARGS__ ", got: ") + cb_ex_.what());   \
        }                                                                                           \
    } while (false)

#define CB_CHECK_THROWS(...) CB_CHECK_THROWS_AS(std::exception, __VA_ARGS__)

#define CB_CHECK_NOTHROW(...)                                                                       \
    do {                                                                                            \
        ::cb::testing::count_check();                                                               \
        try {                                                                                       \
            __VA_ARGS__;                                                                            \
        } catch (const ::cb::testing::Skipped&) {                                                   \
            throw;                                                                                  \
        } catch (const std::exception& cb_ex_) {                                                    \
            ::cb::testing::record_failure(__FILE__, __LINE__,                                       \
                std::string("unexpected exception from: " #__VA_ARGS__ ": ") + cb_ex_.what());      \
        }                                                                                           \
    } while (false)
