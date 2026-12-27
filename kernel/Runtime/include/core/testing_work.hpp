// core/testing_work.hpp -- the folder a test makes its files in where the system's temporary one will not do (long programs built by a compiler, a
// folder beside the checkout's own tools). Each run of the test program has one of its own: with a folder by a fixed name, two runs at once emptied
// it under each other.
#pragma once

#include <filesystem>
#include <string_view>

namespace cb::testing {

// <checkout>/work/test-runs/<this run>/<relative>; the run's folder is made, `relative` is not. It goes when the run ends, unless a test failed.
std::filesystem::path work_path(std::string_view relative);

// The test program ends: `keep` leaves the folder to be looked at (one left for more than a day goes with a later run).
void finish_work(bool keep);

}  // namespace cb::testing
