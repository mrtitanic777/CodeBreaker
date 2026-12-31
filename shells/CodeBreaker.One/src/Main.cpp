// CodeBreaker as one file. Its other programs are this one started again under their names, so each still has a process of its own: a crash in
// the decompiler costs one function, and only a process that is the judge can record that a function is right.
#include "CodeBreakerProgram.hpp"
#include "JudgeProgram.hpp"
#include "PartProgram.hpp"
#include "WorkerProgram.hpp"

#include "core/fs.hpp"
#include "core/parts.hpp"
#include "decompile/engine/governor_account.hh"

int cb_decompiler_program(int argc, char** argv);
int cb_pcodecheck_program(int argc, char** argv);

int main(int argumentCount, char** arguments) {
    switch (FindPartProgram(argumentCount > 0 ? arguments[0] : "")) {
        case PartDecompiler: return cb_decompiler_program(argumentCount, arguments);
        case PartPcodeCheck: return cb_pcodecheck_program(argumentCount, arguments);
        case PartWorker: return WorkerProgram(argumentCount, arguments);
        case PartJudge:
            governor::in_shared_process();
            cb::parts::run_as(cb::fs::program_file("Judge"));
            return RunJudge(argumentCount, arguments);
        case PartCodeBreaker: break;
    }
    governor::in_shared_process();
    return RunCodeBreaker(argumentCount, arguments);
}
