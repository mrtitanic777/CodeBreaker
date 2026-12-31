// engine/judge_crash.hpp -- what a judge that crashed left behind, taken out of its hand-over folder before that is removed.
#pragma once

#include <cstddef>
#include <filesystem>
#include <string>

namespace cb::engine {

inline constexpr std::size_t kCrashesKept = 3;   // (a dump is some megabytes)

// The crash-*.txt and crash-*.dmp of `folder` (core/crash_dump.hpp writes them) moved to <state>/judge_crashes, where the last kCrashesKept crashes stay. Says where
// they are, for the end of a message; empty: there were none, or they could not be kept. Throws nothing: it is called where something already went wrong.
std::string keep_crashes(const std::filesystem::path& folder, const std::filesystem::path& state);

}  // namespace cb::engine
