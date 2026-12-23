// app/crash_report.hpp -- what the program says when it crashes (Windows/, Posix/).
#pragma once

namespace cb::app {

// From now on a crash of this process says on stderr what it was and where. (Only on Windows; elsewhere the system's own core dump.)
void report_crashes();

}  // namespace cb::app
