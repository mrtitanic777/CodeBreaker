// build/owide/Windows/ide_host.hpp -- the host side of the OpenWatcom IDE interface (idedll.h), for every tool CodeBreaker runs in-process
// (x86cc: wcc and wcc386; x86link: wlink). It is what each tool's own driver is (watcom/c/idedrv.c with maindrv.c): init, pass the
// init info, run once with the command line, fini; the messages come through the same callbacks, formatted by the tool's own
// IdeMsgFormat, banner/debug/notes on stdout and the rest on stderr; GetInfo answers environment variables from the run's
// environment first, then the process's. What differs between the tools is a Tool: its entry points, its names, and whether it
// keeps a run between compiles.
#pragma once

#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "build/owide/run.hpp"

extern "C" {
#include "build/x86link/support/watcom/h/idedll.h"   // (the interface both tools' headers share: the compilers' copy has only IDEFreeRun more)
}

namespace cb::build::owide {

// A tool's IDE entry points (idedll.h's) and what the host needs to know of it.
struct Tool {
    const char* name;   // "x86cc": its errors' prefix and the folder scope's name
    const char* noun;   // "compiler": "x86cc: the compiler would not start"
    IDEBool(IDEAPI* init)(IDECBHdl, IDECallBacks*, IDEDllHdl*);
    IDEBool(IDEAPI* pass_info)(IDEDllHdl, IDEInitInfo*);
    void(IDEAPI* fini)(IDEDllHdl);
    int(IDEAPI* run)(IDEDllHdl, const char*, IDEBool*);
    void (*format)(IDECBHdl, const IDEMsgInfo*, char*, size_t, IDEMsgInfoFn);
    void(IDEAPI* free_run)(IDEDllHdl) = nullptr;   // the compilers': frees the run kept at the end of a compile (null: none is kept)
    bool fresh_stack = false;                      // the compilers': a run starts on a zeroed stack, as a new process's does
    // Runs that ended, new again, for the next ones (IDEInitDLL takes one). As many are kept as ran at once, up to kMaxSpares.
    static constexpr std::size_t kMaxSpares = 16;
    mutable std::mutex spares_mutex;
    mutable std::vector<IDEDllHdl> spares;
};

// One run of `tool` with `command` (what follows its name on a command line), in `folder`: the tool's file layer resolves every
// name against the folder, the process's working folder stays as it was. `environment` overrides the process's variables for the
// run. Any number may run at once, each on its own thread. `before_run` is called after the init info is passed and `after_run` after the run
// (when before_run was): the compilers hand their caller's bodies over between the two.
Run run(const Tool& tool, const std::string& command, const std::filesystem::path& folder,
        const std::map<std::string, std::string>& environment, const std::function<void()>& before_run = {},
        const std::function<void()>& after_run = {});

// A variable as the tool sees it: the run's environment (names compared without case), else the process's.
std::optional<std::string> environment_value(const std::map<std::string, std::string>& environment, const std::string& name);

using RunFn = std::function<Run(const std::vector<std::string>& args, const std::filesystem::path& folder,
                                const std::map<std::string, std::string>& environment)>;

// From now on process::run runs each program named in `programs` (lower case, with and without .exe) with its function instead
// of starting it, unless the process's variable `choice` is "exe".
void install(const char* choice, std::vector<std::pair<std::string, RunFn>> programs);

}  // namespace cb::build::owide
