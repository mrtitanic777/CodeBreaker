// app/crash_report.hpp -- what the program says when it crashes (Windows/, Posix/).
#pragma once

#include <filesystem>

namespace cb::app {

// From now on a crash of this process says on stderr what it was and where. (Only on Windows; elsewhere the system's own core dump.)
void report_crashes();

// Also write it to this file (appending); an empty path stops.
void crashes_to_file(const std::filesystem::path& file);

}  // namespace cb::app
