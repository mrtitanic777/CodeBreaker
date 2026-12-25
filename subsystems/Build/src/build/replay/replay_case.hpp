// build/replay/replay_case.hpp -- what the replays of captured tool runs share (x86cc_replay.cpp, x86link_replay.cpp): a case's
// folder set up from its capture, the folder of each case's outcome, and the walk over a corpus. The replays are the proof of the
// tools, not part of them: this library (cb_build_replay) is linked by the tests and the replay programs, never by codebreaker.
#pragma once

#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "build/replay/paths.hpp"

namespace cb::build::replay {

struct Outcome {
    std::string id;     // the case's folder name
    bool same = false;
    bool skipped = false;   // the capture lacks an input: not run again (why says which)
    std::string why;    // what differed (empty when the same)
};

// A case as it is run: its capture, the folder it is run in, and the recorded folders mapped into it.
struct Case {
    nlohmann::json json;                         // case.json
    std::filesystem::path root;                  // <scratch>/<id>: the case's own folder, its working folder root/cwd
    paths::PathMap map;
    std::map<std::string, std::string> env;      // the run's environment, its folders mapped
    std::vector<std::string> args;               // the run's arguments, its folders mapped
};

// Sets the case up under `scratch`: each input where the run had it (the recorded working folder is <root>/cwd, WATCOM is
// `watcom`, any other folder <root>/other/<n>), and the same mapping made in the arguments and the environment. An input for which
// `text_input(as)` holds is a text that names folders (a link script): its folders are mapped too.
Case set_up(const std::filesystem::path& case_dir, const std::filesystem::path& blobs, const std::filesystem::path& scratch,
            const std::filesystem::path& watcom, const std::function<bool(const std::string&)>& text_input = {});

// Closes a case's outcome: `why` lists what differed; the run's own messages are kept beside the case when it did (named
// <tool>.stdout.txt / <tool>.stderr.txt, to compare with case.json's), and the case's folder is removed when it did not.
void finish(Outcome& o, const Case& c, const std::string& tool, const std::vector<std::string>& why, const std::string& out,
            const std::string& err);

// Every case of `corpus` (a folder of <id>/case.json), through `one`; a case that throws is a difference, said.
// `jobs` cases at once, each on a thread of its own; the outcomes are in the order of the cases' names.
std::vector<Outcome> run_all(const std::filesystem::path& corpus,
                             const std::function<Outcome(const std::filesystem::path& case_dir, const std::filesystem::path& blobs)>& one,
                             unsigned jobs = 1);

}  // namespace cb::build::replay
