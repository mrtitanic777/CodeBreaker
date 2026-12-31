#include "core/dos_name.hpp"
#include "core/fs.hpp"

#include <chrono>
#include <fstream>
#include <iterator>
#include <thread>

#include "core/testing.hpp"

using namespace cb;
namespace stdfs = std::filesystem;

namespace {

#ifdef _WIN32
constexpr bool kWindows = true;
// Windows names are case-insensitive and either slash separates; a path may be spelled past MAX_PATH with the \\?\ prefix.
void check_path_spelling() {
    CB_CHECK(fs::same_path("C:/Windows/System32", "c:\\windows\\system32\\"));
    CB_CHECK(fs::same_path("C:/a/../b", "C:/B"));
    CB_CHECK(!fs::same_path("C:/a", "C:/b"));
    CB_CHECK(fs::long_path("C:/x/y").native().starts_with(L"\\\\?\\C:\\"));
    CB_CHECK(fs::long_path(L"\\\\?\\C:\\already").native() == L"\\\\?\\C:\\already");
}
#else
constexpr bool kWindows = false;
void check_path_spelling() {
    CB_CHECK(fs::same_path("/usr/lib/../bin", "/usr/bin/"));
    CB_CHECK(!fs::same_path("/usr/bin", "/USR/bin"));   // (names differ by case on POSIX)
    CB_CHECK(!fs::same_path("/a", "/b"));
    CB_CHECK_EQ(fs::long_path("/x/y/../z").generic_string(), "/x/z");
}
#endif

}  // namespace

CB_TEST("core.fs.write_read_roundtrip", [] {
    fs::ScopedTempDir dir("cbfs");
    const stdfs::path file = dir.path() / "sub" / "deeper" / "data.bin";   // parents are created
    const Bytes data = {0, 1, 2, 255, 0, 7};
    fs::write_file(file, data);
    CB_CHECK(fs::read_file(file) == data);
    CB_CHECK_EQ(fs::file_size(file), 6u);
    fs::write_text(dir.path() / "t.txt", "hello\n");
    CB_CHECK_EQ(fs::read_text(dir.path() / "t.txt"), "hello\n");
    fs::write_file(file, Bytes{});                      // truncates
    CB_CHECK_EQ(fs::read_file(file).size(), 0u);
});

CB_TEST("core.fs.errors_have_the_right_type", [] {
    fs::ScopedTempDir dir("cbfs");
    CB_CHECK_THROWS_AS(NotFoundError, fs::read_file(dir.path() / "missing.bin"));
    CB_CHECK_THROWS_AS(NotFoundError, fs::read_text(dir.path() / "nodir" / "missing.bin"));
    CB_CHECK_THROWS_AS(IoError, fs::file_size(dir.path() / "missing.bin"));
    CB_CHECK_THROWS_AS(IoError, fs::read_file(dir.path()));   // a directory is not a file
    CB_CHECK_THROWS_AS(NotFoundError, fs::MappedFile(dir.path() / "missing.bin"));
    try {
        (void)fs::read_file(dir.path() / "missing.bin");
    } catch (const NotFoundError& e) {
        CB_CHECK_EQ(e.exit_code(), kExitNotFound);
        CB_CHECK_EQ(e.os_code(), 2);
    }
});

CB_TEST("core.fs.atomic_write_waits_for_who_has_the_file_open", [] {
    fs::ScopedTempDir dir("cbfs");
    const stdfs::path file = dir.path() / "state.json";
    fs::write_file_atomic(file, as_bytes("first"));
    std::ifstream reader(file);   // (as a virus scanner does; Windows replaces no file that is open like this)
    CB_CHECK(reader.is_open());
    std::jthread closes([&reader] {
        std::this_thread::sleep_for(std::chrono::milliseconds(60));
        reader.close();
    });
    fs::write_file_atomic(file, as_bytes("second"));
    CB_CHECK_EQ(fs::read_text(file), "second");
    // what will not go away is said at once, and leaves no temp file
    fs::make_dirs(dir.path() / "folder" / "inside");
    CB_CHECK_THROWS_AS(IoError, fs::write_file_atomic(dir.path() / "folder", as_bytes("x")));
    CB_CHECK_EQ(std::distance(stdfs::directory_iterator(dir.path()), stdfs::directory_iterator()), 2);
});

CB_TEST("core.fs.atomic_write_replaces", [] {
    fs::ScopedTempDir dir("cbfs");
    const stdfs::path file = dir.path() / "state.json";
    fs::write_file_atomic(file, as_bytes("first"));
    fs::write_file_atomic(file, as_bytes("second, longer"));
    CB_CHECK_EQ(fs::read_text(file), "second, longer");
    size_t entries = 0;
    for (const auto& e : stdfs::directory_iterator(dir.path())) { (void)e; ++entries; }
    CB_CHECK_EQ(entries, 1u);   // no temp file left behind
});

CB_TEST("core.fs.mapped_file", [] {
    fs::ScopedTempDir dir("cbfs");
    Bytes data(100000);
    for (size_t i = 0; i < data.size(); ++i) data[i] = static_cast<std::uint8_t>(i * 7);
    fs::write_file(dir.path() / "big.bin", data);
    fs::MappedFile m(dir.path() / "big.bin");
    CB_CHECK_EQ(m.view().size(), data.size());
    CB_CHECK(equal_bytes(m.view(), data));
    fs::MappedFile moved(std::move(m));
    CB_CHECK_EQ(moved.view().size(), data.size());
    CB_CHECK_EQ(m.view().size(), 0u);   // NOLINT: a moved-from mapping is empty
    fs::write_file(dir.path() / "empty.bin", Bytes{});
    fs::MappedFile e(dir.path() / "empty.bin");
    CB_CHECK_EQ(e.view().size(), 0u);
});

CB_TEST("core.fs.scoped_temp_dir_cleans_up", [] {
    stdfs::path kept;
    {
        fs::ScopedTempDir dir("cbfs");
        kept = dir.path();
        fs::write_text(kept / "a" / "b.txt", "x");
        CB_CHECK(stdfs::is_directory(kept));
    }
    CB_CHECK(!stdfs::exists(kept));
    // also on an exception
    stdfs::path thrown;
    try {
        fs::ScopedTempDir dir("cbfs");
        thrown = dir.path();
        fs::write_text(thrown / "x.txt", "x");
        throw UsageError("boom");
    } catch (const UsageError&) {
    }
    CB_CHECK(!stdfs::exists(thrown));
    // release keeps it
    stdfs::path released;
    {
        fs::ScopedTempDir dir("cbfs");
        released = dir.release();
    }
    CB_CHECK(stdfs::is_directory(released));
    fs::remove_tree(released);
    CB_CHECK(!stdfs::exists(released));
});

CB_TEST("core.fs.remove_tree_while_stops_when_told", [] {
    const fs::ScopedTempDir dir("cb-fs");
    for (int i = 0; i < 20; ++i) fs::write_text(dir.path() / "tree" / std::to_string(i % 4) / std::to_string(i), "x");
    int asked = 0;
    CB_CHECK(!fs::remove_tree_while(dir.path() / "tree", [&] { return ++asked < 10; }));
    CB_CHECK(fs::is_there(dir.path() / "tree"));
    CB_CHECK(fs::remove_tree_while(dir.path() / "tree", [] { return true; }));
    CB_CHECK(!fs::is_there(dir.path() / "tree"));
    CB_CHECK(fs::remove_tree_while(dir.path() / "tree", [] { return true; }));      // (it is not there)
    CB_CHECK(!fs::is_link(dir.path()));
});

CB_TEST("core.fs.remove_tree_handles_read_only", [] {
    fs::ScopedTempDir dir("cbfs");
    const stdfs::path file = dir.path() / "tree" / "ro.txt";
    fs::write_text(file, "locked");
    stdfs::permissions(file, stdfs::perms::owner_read, stdfs::perm_options::replace);   // read-only attribute
    CB_CHECK(fs::remove_tree(dir.path() / "tree") >= 1u);
    CB_CHECK(!stdfs::exists(dir.path() / "tree"));
    CB_CHECK_EQ(fs::remove_tree(dir.path() / "never-existed"), 0u);
});

CB_TEST("core.fs.copy_tree", [] {
    fs::ScopedTempDir dir("cbfs");
    fs::write_text(dir.path() / "src" / "a.txt", "A");
    fs::write_text(dir.path() / "src" / "d" / "b.txt", "B");
    fs::copy_tree(dir.path() / "src", dir.path() / "dst");
    CB_CHECK_EQ(fs::read_text(dir.path() / "dst" / "a.txt"), "A");
    CB_CHECK_EQ(fs::read_text(dir.path() / "dst" / "d" / "b.txt"), "B");
    CB_CHECK_THROWS_AS(NotFoundError, fs::copy_tree(dir.path() / "nothing", dir.path() / "dst2"));
});

CB_TEST("core.fs.unicode_paths", [] {
    fs::ScopedTempDir dir("cbfs");
    const stdfs::path p = dir.path() / fs::from_text("caf\xC3\xA9 \xE4\xBD\xA0.txt");
    fs::write_text(p, "u");
    CB_CHECK_EQ(fs::read_text(p), "u");
    CB_CHECK(fs::to_text(p).find("caf\xC3\xA9 \xE4\xBD\xA0.txt") != std::string::npos);
    if (kWindows) CB_CHECK_EQ(fs::to_text(fs::from_text("a/b\\c")), "a/b/c");   // (a backslash separates on Windows only)
});

CB_TEST("core.fs.same_path_and_long_path", [] {
    check_path_spelling();
    // A path past MAX_PATH is readable and writable.
    fs::ScopedTempDir dir("cbfs");
    stdfs::path deep = dir.path();
    for (int i = 0; i < 12; ++i) deep /= std::string(30, static_cast<char>('a' + i));
    fs::write_text(deep / "f.txt", "long");
    CB_CHECK(deep.native().size() > 260);
    CB_CHECK_EQ(fs::read_text(deep / "f.txt"), "long");
});

CB_TEST("core.fs.scoped_env", [] {
    CB_CHECK(!fs::get_env("CB_TEST_ENV_VAR").has_value());
    {
        fs::ScopedEnv a("CB_TEST_ENV_VAR", "one");
        CB_CHECK_EQ(*fs::get_env("CB_TEST_ENV_VAR"), "one");
        {
            fs::ScopedEnv b("CB_TEST_ENV_VAR", "two\xC3\xA9");
            CB_CHECK_EQ(*fs::get_env("CB_TEST_ENV_VAR"), "two\xC3\xA9");
        }
        CB_CHECK_EQ(*fs::get_env("CB_TEST_ENV_VAR"), "one");
        fs::ScopedEnv c("CB_TEST_ENV_VAR", std::nullopt);
        CB_CHECK(!fs::get_env("CB_TEST_ENV_VAR").has_value());
    }
    CB_CHECK(!fs::get_env("CB_TEST_ENV_VAR").has_value());
});

CB_TEST("core.fs.make_dirs", [] {
    fs::ScopedTempDir dir("cbfs");
    const stdfs::path deep = dir.path() / "a" / "b" / "c";
    fs::make_dirs(deep);                                // every missing level
    CB_CHECK(stdfs::is_directory(deep));
    fs::make_dirs(deep);                                // already there: nothing to do
    fs::make_dirs(deep / "");                           // a trailing separator
    fs::make_dirs(stdfs::path());                       // nothing asked
    fs::make_dirs(dir.path());
    fs::write_text(dir.path() / "file", "x");
    CB_CHECK_THROWS_AS(IoError, fs::make_dirs(dir.path() / "file"));              // a file is in the way
    CB_CHECK_THROWS_AS(IoError, fs::make_dirs(dir.path() / "file" / "below"));    // below a file
    const stdfs::path far = dir.path() / std::string(100, 'q') / std::string(100, 'r') / std::string(100, 's');   // a long path
    fs::make_dirs(far);
    CB_CHECK(stdfs::is_directory(fs::long_path(far)));
});

CB_TEST("core.fs.safe_join_keeps_names_inside_root", [] {
    const stdfs::path root = stdfs::path("base") / "out";
    CB_CHECK(fs::safe_join(root, "a/b/c.class") == root / "a" / "b" / "c.class");
    CB_CHECK(fs::safe_join(root, "a\\b.txt") == root / "a" / "b.txt");
    CB_CHECK(fs::safe_join(root, "./a//b") == root / "a" / "b");
    CB_CHECK(fs::safe_join(root, "a/b/").has_value());
    CB_CHECK(fs::safe_join(root, "..a/b..").has_value());   // (dots inside a name are fine)
    for (const char* bad : {"", ".", "/", "../x", "a/../../x", "a/..", "/etc/passwd", "\\x", "C:", "C:/x", "C:\\x", "D:foo",
                            "a/C:/x", "a/b:stream", "a\\..\\..\\x", "//server/share/x"}) {
        CB_CHECK(!fs::safe_join(root, bad).has_value());
    }
    CB_CHECK(!fs::safe_join(root, std::string_view("a\0b", 3)).has_value());
});

CB_TEST("core.fs.a_dos_name_is_the_file_here", [] {
    fs::ScopedTempDir dir("cbdos");
    const stdfs::path file = dir.path() / "lib286" / "win" / "windows.lib";
    fs::write_text(file, "x");
    const std::string base = fs::to_text(dir.path());
    if (kWindows) {
        CB_CHECK_EQ(fs::dos_name(base + "\\LIB286\\Win"), base + "\\LIB286\\Win");   // (the system finds it)
        return;
    }
    CB_CHECK_EQ(fs::dos_name(base + "\\LIB286\\Win\\WINDOWS.LIB"), fs::to_text(file));
    CB_CHECK_EQ(fs::dos_name(base + "\\Lib286\\New.obj"), base + "/lib286/New.obj");   // (a file to be made keeps its name)
    CB_CHECK_EQ(fs::dos_name(base + "/none\\a.C"), base + "/none/a.C");
    fs::write_text(dir.path() / "lib286" / "New.obj", "x");   // (seen at once, though the folder was listed before)
    CB_CHECK_EQ(fs::dos_name(base + "\\LIB286\\NEW.OBJ"), base + "/lib286/New.obj");
    CB_CHECK_EQ(fs::dos_name(""), "");
});

// The same number whatever compiler made the program: two programs share what is kept under it.
CB_TEST("core.fs.a_kept_time_counts_from_1970", [] {
    CB_CHECK_EQ(fs::kept_time(std::filesystem::file_time_type::min()), std::int64_t{0});
    const std::chrono::sys_seconds billion{std::chrono::seconds{1'000'000'000}};
    CB_CHECK_EQ(fs::kept_time(std::chrono::time_point_cast<std::filesystem::file_time_type::duration>(std::chrono::clock_cast<std::chrono::file_clock>(billion))),
                std::int64_t{10'000'000'000'000'000});
});

CB_TEST("core.fs.is_plain_name", [] {
    CB_CHECK(fs::is_plain_name("kernel32.dll"));
    CB_CHECK(fs::is_plain_name("a..b"));
    for (const char* bad : {"", ".", "..", "a/b", "a\\b", "../x", "C:x", "/x"}) CB_CHECK(!fs::is_plain_name(bad));
    CB_CHECK(!fs::is_plain_name(std::string_view("a\0b", 3)));
});
