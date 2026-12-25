// engine/judge_program.hpp -- judging a module in Judge.exe, from both sides: the program that asks, and the judge's part.
//
// What travels: a job file (the checkout, the state folder, the module), the module as it was decompiled and built (Made, for a kind that
// hands over; the judge does those itself for the others), a file of steps the judge adds a line to as it goes, a file
// whose being there asks it to stop, and its answer (the Outcome). The verdicts themselves are in the function store, where only the
// judge can put a match (store/judge_seat.hpp).
#pragma once

#include <filesystem>

#include "base/config.hpp"
#include "jobs/workers.hpp"
#include "verify/reconstruct.hpp"

namespace cb::engine {

// Judge.exe: in the folder of the decompiler's program when CB_DECOMPILER_BIN names it, else beside the running program.
std::filesystem::path judge_program();

// `made` judged by Judge.exe, or without one the whole of Reconstructor::run done there; `services` gives the progress, stop and log it is told by. Throws Stopped as a run does,
// and ToolError when the judge is missing or fails.
verify::reconstruct::Outcome judge_in_program(const config::Config& config, const std::filesystem::path& module, const verify::reconstruct::Made* made,
                                              const verify::reconstruct::Services& services, bool workers);

// The judge's side: everything its process can be started for.
void register_judge_kinds(jobs::WorkerKinds& kinds);

}  // namespace cb::engine
