// build/replay/x86cc_replay.hpp -- the proof of x86cc: every wcc / wcc386 run CodeBreaker made, as build/capture saved it
// (<corpus>/<id>/case.json with "program", out/, <corpus>/blobs/<sha1>), compiled again in-process and compared with what
// the program wrote.
//
// A case is set up in a folder of its own under `scratch` as x86link's are (x86link_replay.hpp): each input where
// the run had it, the recorded folders mapped into the case's (the working folder to <case>/cwd, WATCOM to the OpenWatcom
// given, any other folder to <case>/other/<n>), in the arguments and the environment too. The case is the same when the
// exit code, every output file (the object byte for byte, but for the times of the files it depends on: see x86cc_replay.cpp)
// and the messages (the folders mapped back) are.
#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "build/replay/replay_case.hpp"

namespace cb::build::x86cc::replay {

using Outcome = ::cb::build::replay::Outcome;

Outcome one(const std::filesystem::path& case_dir, const std::filesystem::path& blobs, const std::filesystem::path& scratch,
            const std::filesystem::path& watcom);
std::vector<Outcome> all(const std::filesystem::path& corpus, const std::filesystem::path& scratch, const std::filesystem::path& watcom,
                         unsigned jobs = 1);   // (`jobs` at once, each on a thread of its own)

}  // namespace cb::build::x86cc::replay
