// Tests of codebreaker.log (run_log.hpp): where it goes, what a run and a conversion write, and that it can be turned off.
#include "app/run_log.hpp"

#include "app/commands.hpp"
#include "app/convert.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/log.hpp"
#include "core/testing.hpp"

namespace cb::app {
namespace {

// The log at `file` for the life of the object.
struct Logged {
    explicit Logged(const std::filesystem::path& file) { log::set_file(file, kRunLogBytes); }
    ~Logged() { log::set_file({}); }
};

CB_TEST("app.run_log.it_is_in_the_state_folder_unless_told_otherwise", [] {
    fs::ScopedTempDir dir("cbrunlog");
    fs::ScopedEnv state("CB_STATE", fs::to_text(dir.path() / "state"));
    const config::Config config = config::Config::load(dir.path());
    {
        fs::ScopedEnv unset("CB_LOG_FILE", std::nullopt);
        CB_CHECK(run_log_file(config) == (dir.path() / "state" / "codebreaker.log").lexically_normal());
    }
    {
        fs::ScopedEnv off("CB_LOG_FILE", "0");
        CB_CHECK(run_log_file(config).empty());
    }
    fs::ScopedEnv other("CB_LOG_FILE", fs::to_text(dir.path() / "mine.log"));
    CB_CHECK(run_log_file(config) == (dir.path() / "mine.log").lexically_normal());
});

CB_TEST("app.run_log.the_setting_names_it_or_turns_it_off", [] {
    fs::ScopedTempDir dir("cbrunlog");
    fs::ScopedEnv unset("CB_LOG_FILE", std::nullopt);
    fs::write_text(dir.path() / "settings.json", "{\"log_file\": \"logs/cb.log\"}");
    CB_CHECK(run_log_file(config::Config::load(dir.path())) == (dir.path() / "logs" / "cb.log").lexically_normal());
    fs::write_text(dir.path() / "settings.json", "{\"log_file\": \"off\"}");
    CB_CHECK(run_log_file(config::Config::load(dir.path())).empty());
    fs::write_text(dir.path() / "settings.json", "{\"log_file\": false}");
    CB_CHECK(run_log_file(config::Config::load(dir.path())).empty());
});

CB_TEST("app.run_log.a_run_has_a_start_and_an_end", [] {
    fs::ScopedTempDir dir("cbrunlog");
    const std::filesystem::path file = dir.path() / "codebreaker.log";
    {
        const Logged logged(file);
        const std::vector<std::string> args{"info", "C:/My Files/a.exe"};
        CB_CHECK_EQ(RunRecord(args).finish(3), 3);
        RunRecord(std::vector<std::string>{}).finish(0);
        RunRecord(std::vector<std::string>{std::string(9000, 'x')}).finish(0);
    }
    const std::string text = fs::read_text(file);
    CB_CHECK(text.find("codebreaker info \"C:/My Files/a.exe\" (in ") != std::string::npos);
    CB_CHECK(text.find("end: exit code 3 after 0.0 s\n") != std::string::npos);
    CB_CHECK(text.find(", the window (in ") != std::string::npos);
    CB_CHECK(text.size() < 4000);   // (the long command line is cut)
});

CB_TEST("app.run_log.the_error_a_command_ends_with_is_kept", [] {
    fs::ScopedTempDir dir("cbrunlog");
    const std::filesystem::path file = dir.path() / "codebreaker.log";
    {
        testing::CapturedStd captured;
        const Logged logged(file);
        CommandTable table{Environment{}};
        table.set("info", [](std::span<const std::string>) -> int { throw UsageError("no such thing"); });
        CB_CHECK(table.main({"info"}) != 0);
    }
    CB_CHECK(fs::read_text(file).find("] error: no such thing\n") != std::string::npos);
});

CB_TEST("app.run_log.a_conversion_says_its_file_and_how_it_ended", [] {
    fs::ScopedTempDir dir("cbrunlog");
    const std::filesystem::path file = dir.path() / "codebreaker.log";
    {
        const Logged logged(file);
        convert::Request request;
        request.input = dir.path() / "gone.exe";
        const std::atomic<bool> cancel{false};
        CB_CHECK(convert::convert(request, convert::standard_planner(), {}, cancel).state == convert::State::Failed);
    }
    const std::string text = fs::read_text(file);
    CB_CHECK(text.find("convert: ") != std::string::npos);
    CB_CHECK(text.find("gone.exe: failed after ") != std::string::npos);
    CB_CHECK(text.find("The file was not found") != std::string::npos);
});

CB_TEST("app.run_log.times_are_written_plainly", [] {
    using namespace std::chrono_literals;
    CB_CHECK_EQ(log_seconds(440ms), "0.4 s");
    CB_CHECK_EQ(log_seconds(59990ms), "1 min 0 s");
    CB_CHECK_EQ(log_seconds(192s), "3 min 12 s");
});

}  // namespace
}  // namespace cb::app
