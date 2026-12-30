// app/run_log.cpp -- see run_log.hpp.
#include "app/run_log.hpp"

#include <format>

#include "app/crash_report.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/log.hpp"
#include "core/version.hpp"

namespace cb::app {

namespace {

constexpr std::size_t kCommandShown = 2000;   // (a command line may be 32 KB; its beginning says which run it was)

std::string command_text(std::span<const std::string> args) {
    std::string out = "codebreaker";
    for (const std::string& a : args) {
        const bool quoted = a.empty() || a.find_first_of(" \t") != std::string::npos;
        out += quoted ? " \"" + a + "\"" : " " + a;
        if (out.size() > kCommandShown) {
            std::size_t end = kCommandShown;
            while (end > 0 && (static_cast<unsigned char>(out[end]) & 0xC0) == 0x80) --end;   // (not in the middle of a character)
            return out.substr(0, end) + " ...";
        }
    }
    return out;
}

}  // namespace

std::filesystem::path run_log_file(const config::Config& config) {
    std::string named = env::get("CB_LOG_FILE").value_or("");
    if (named.empty()) named = config.text("log_file");
    if (named.empty()) return config.state() / "codebreaker.log";
    if (env::is_off(named)) return {};
    const std::filesystem::path p = fs::from_text(named);
    return (p.is_relative() ? config.checkout_root() / p : p).lexically_normal();
}

void open_run_log(const config::Config& config) {
    const std::filesystem::path file = run_log_file(config);
    // (what this program starts writes to the same file, though its state folder may be another: state_beside_input)
    fs::set_env("CB_LOG_FILE", file.empty() ? std::string("0") : fs::to_text(file));
    log::set_file(file, kRunLogBytes);
    crashes_to_file(file);
}

std::string log_seconds(std::chrono::steady_clock::duration taken) {
    const double seconds = std::chrono::duration<double>(taken).count();
    if (seconds < 59.95) return std::format("{:.1f} s", seconds);
    const auto whole = static_cast<long long>(seconds + 0.5);
    return std::format("{} min {} s", whole / 60, whole % 60);
}

RunRecord::RunRecord(std::span<const std::string> args) {
    std::error_code ec;
    log::record(std::format("start: CodeBreaker {}, {} (in {})", kVersion, args.empty() ? std::string("the window") : command_text(args),
                            fs::to_text(std::filesystem::current_path(ec))));
}

int RunRecord::finish(int exit_code) const {
    log::record(std::format("end: exit code {} after {}", exit_code, log_seconds(std::chrono::steady_clock::now() - started_)));
    return exit_code;
}

}  // namespace cb::app
