// RunJudge: takes the judge's seat, then does the job another program started it for.
#include "JudgeProgram.hpp"

#include "core/crash_dump.hpp"
#include "core/fs.hpp"
#include "decompile/capstone_provider.hpp"
#include "engine/judge_program.hpp"
#include "jobs/workers.hpp"
#include "store/judge_seat.hpp"

#include <cstdio>
#include <filesystem>
#include <optional>
#include <string_view>

namespace {

// The folder of the hand-over this process is started for: named itself, or by a file in it (the share of a judgement).
std::filesystem::path FolderOfJob(std::string_view named) {
    const std::filesystem::path place = cb::fs::from_text(named);
    std::error_code ignored;
    return std::filesystem::is_directory(place, ignored) ? place : place.parent_path();
}

}  // namespace

int RunJudge(int argumentCount, char** arguments) {
    if (argumentCount > 3 && arguments[1] == cb::jobs::kWorkerFlag) cb::write_crashes_to(FolderOfJob(arguments[3]));
    cb::store::take_judge_seat();
    cb::decompile::install_capstone_provider();
    cb::jobs::WorkerKinds kinds;
    cb::engine::register_judge_kinds(kinds);
    if (const std::optional<int> code = cb::jobs::run_as_worker(kinds, argumentCount, arguments)) {
        return *code;
    }
    std::fputs("Judge.exe is started by CodeBreaker, which gives it a program to judge: codebreaker measure <module>\n", stderr);
    return 1;
}
