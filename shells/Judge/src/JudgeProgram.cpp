// RunJudge: takes the judge's seat, then does the job another program started it for.
#include "JudgeProgram.hpp"

#include "decompile/capstone_provider.hpp"
#include "engine/judge_program.hpp"
#include "jobs/workers.hpp"
#include "store/judge_seat.hpp"

#include <cstdio>
#include <optional>

int RunJudge(int argumentCount, char** arguments) {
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
