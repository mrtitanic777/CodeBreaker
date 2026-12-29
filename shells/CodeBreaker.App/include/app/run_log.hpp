// app/run_log.hpp -- codebreaker.log: what CodeBreaker was asked to do and how it ended, kept from run to run.
//
// Each line has its date, time and process. A run is a "start:" line (the command, or the window) and an "end:" line (the exit code and how long
// it took); between them are the files converted, warnings and errors, and a crash with where it was. A start with no end is a run that was
// stopped from outside. The file is <state>/codebreaker.log unless CB_LOG_FILE or the setting "log_file" names another; "0" or "off" there
// keeps none. At kRunLogBytes it becomes codebreaker.old.log, in place of the one before.
#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>

#include "base/config.hpp"

namespace cb::app {

inline constexpr std::uint64_t kRunLogBytes = 4 * 1024 * 1024;

// Where the log goes; empty when it is turned off.
std::filesystem::path run_log_file(const config::Config& config);

// From now on this process, crashes included, and the CodeBreaker processes it starts write to the log.
void open_run_log(const config::Config& config);

// How long something took, as the log says it: "0.4 s", "3 min 12 s".
std::string log_seconds(std::chrono::steady_clock::duration taken);

// One run of the program: its start line as it is made, its end line when finished.
class RunRecord {
public:
    explicit RunRecord(std::span<const std::string> args);   // no arguments: the window
    int finish(int exit_code) const;                         // gives the code back

private:
    std::chrono::steady_clock::time_point started_ = std::chrono::steady_clock::now();
};

}  // namespace cb::app
