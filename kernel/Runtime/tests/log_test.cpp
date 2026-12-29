#include "core/log.hpp"

#include <format>


#include "core/fs.hpp"
#include "core/sys.hpp"
#include "core/testing.hpp"

using namespace cb;

namespace {

// Redirect stderr to a file for the life of the object.
using Redirect = sys::StreamRedirect;

}  // namespace

CB_TEST("core.log.levels_filter", [] {
    fs::ScopedTempDir dir("cblog");
    const auto saved = log::level();
    {
        Redirect r(sys::Stream::Err, dir.path() / "err.txt");
        log::set_level(log::Level::Warn);
        log::error("boom");
        log::warn("careful");
        log::info("chatter");
        log::debug("noise");
        log::set_level(log::Level::Debug);
        log::debug("now visible");
    }
    log::set_level(saved);
    const std::string got = fs::read_text(dir.path() / "err.txt");
    CB_CHECK_EQ(got, "error: boom\nwarn: careful\ndebug: now visible\n");
});

CB_TEST("core.log.level_names", [] {
    const auto saved = log::level();
    CB_CHECK(log::set_level_by_name("DEBUG"));
    CB_CHECK(log::level() == log::Level::Debug);
    CB_CHECK(log::set_level_by_name(" info "));
    CB_CHECK(log::level() == log::Level::Info);
    CB_CHECK(!log::set_level_by_name("loud"));
    CB_CHECK(log::level() == log::Level::Info);   // unchanged by a bad name
    CB_CHECK(log::enabled(log::Level::Error));
    CB_CHECK(!log::enabled(log::Level::Debug));
    log::set_level(saved);
});

CB_TEST("core.log.file_and_timestamps", [] {
    fs::ScopedTempDir dir("cblog");
    fs::ScopedEnv quiet("CB_LOG", "info");
    fs::ScopedEnv stamps("CB_LOG_TIME", "1");
    const auto saved = log::level();
    log::init_from_env();
    CB_CHECK(log::level() == log::Level::Info);
    {
        Redirect r(sys::Stream::Err, dir.path() / "err.txt");
        log::set_file(dir.path() / "log" / "run.log");
        log::info("to both");
        log::set_file({});
        log::info("stderr only");
    }
    log::set_timestamps(false);
    log::set_level(saved);
    const std::string file = fs::read_text(dir.path() / "log" / "run.log");
    CB_CHECK(file.find("info: to both\n") != std::string::npos);
    CB_CHECK(file.find("stderr only") == std::string::npos);
    CB_CHECK(file.size() > std::string("info: to both\n").size());   // a timestamp precedes the label
    CB_CHECK(fs::read_text(dir.path() / "err.txt").find("stderr only") != std::string::npos);
});

CB_TEST("core.log.the_file_keeps_warnings_and_records_that_stderr_does_not_show", [] {
    fs::ScopedTempDir dir("cblog");
    const auto saved = log::level();
    {
        Redirect r(sys::Stream::Err, dir.path() / "err.txt");
        log::set_level(log::Level::Error);
        log::set_file(dir.path() / "run.log");
        log::warn("careful");
        log::info("chatter");
        log::record("what happened\nin two lines\n");
        log::set_file({});
        log::record("nowhere");
    }
    log::set_level(saved);
    CB_CHECK_EQ(fs::read_text(dir.path() / "err.txt"), "");
    const std::string file = fs::read_text(dir.path() / "run.log");
    CB_CHECK(file.find("] warn: careful\n") != std::string::npos);
    CB_CHECK(file.find("] what happened\n    in two lines\n") != std::string::npos);
    CB_CHECK(file.find("chatter") == std::string::npos && file.find("nowhere") == std::string::npos);
});

CB_TEST("core.log.a_full_file_becomes_the_old_one", [] {
    fs::ScopedTempDir dir("cblog");
    const auto file = dir.path() / "run.log";
    const auto old = log::old_file(file);
    CB_CHECK_EQ(fs::to_text(old.filename()), "run.old.log");
    log::set_file(file, 2000);
    for (int i = 0; i < 200; ++i) log::record(std::format("line {} of two hundred", i));
    log::set_file({});
    CB_CHECK(fs::file_size(file) <= 2000 && fs::file_size(old) <= 2000);
    CB_CHECK(fs::read_text(file).find("line 199 of") != std::string::npos);   // the newest is in the file
    const std::string both = fs::read_text(old) + fs::read_text(file);
    CB_CHECK(both.find("line 170 of") != std::string::npos && both.find("line 0 of") == std::string::npos);
});

CB_TEST("core.log.out_writes_exact_utf8_to_stdout", [] {
    testing::CapturedStd captured;
    out("{:08x} {}\n", 0xBEEFu, "caf\xC3\xA9");
    out_text("PROGRESS 1 2\n");
    err("not on stdout\n");
    CB_CHECK_EQ(captured.out(), "0000beef caf\xC3\xA9\nPROGRESS 1 2\n");   // \n stays \n; stderr is separate
    CB_CHECK_EQ(captured.err(), "not on stdout\n");
});
