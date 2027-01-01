// CodeBreaker as one file. Its other programs are this one started again under their names, so each still has a process of its own: a crash in
// the decompiler costs one function, and only a process that is the judge can record that a function is right.
#include "CodeBreakerProgram.hpp"
#include "JudgeProgram.hpp"
#include "PartProgram.hpp"
#include "WorkerProgram.hpp"

#include "core/data_file.hpp"
#include "core/fs.hpp"
#include "core/parts.hpp"
#include "decompile/engine/governor_account.hh"

#include <cstdio>

int cb_decompiler_program(int argc, char** argv);
int cb_pcodecheck_program(int argc, char** argv);

namespace {

// Whether the files this program reads are in it: they are added after it is linked.
bool IsWhole() {
    if (cb::data_file::is_root(cb::fs::executable_path().parent_path())) {
        return true;
    }
    std::fputs("CodeBreaker: the files CodeBreaker reads are missing from this program. Please download it again.\n"
               "(Built from source? Add them: codebreaker update --write-data, docs/development/releasing.md)\n", stderr);
    return false;
}

}  // namespace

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
    if (!IsWhole()) {
        return 1;
    }
    governor::in_shared_process();
    return RunCodeBreaker(argumentCount, arguments);
}
