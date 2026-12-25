// store/judge_seat.hpp -- which process may record that a function is right.
//
// One program judges, Judge.exe: it runs the original and the rebuild itself. A store takes "equivalent" and "consistent" from the
// process in the judge's seat only; any process may record that a function differs, did not build or was not judged.
#pragma once

namespace cb::store {

void take_judge_seat();   // for the rest of the process: Judge.exe, and cb_tests, whose judges are part of what it tests
bool in_judge_seat();

}  // namespace cb::store
