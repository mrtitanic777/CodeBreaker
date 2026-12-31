// build/tools/ide_host.hpp -- the host side of the OpenWatcom IDE interface (idedll.h), for x86link (wlink), run in-process.
// It is what the tool's own driver is (watcom/c/idedrv.c with maindrv.c): init, pass the
// init info, run once with the command line, fini; the messages come through the same callbacks, formatted by the tool's own
// IdeMsgFormat, banner/debug/notes on stdout and the rest on stderr; GetInfo answers environment variables from the run's
// environment first, then the process's. A Tool is its entry points and its names.
#pragma once

#include <filesystem>
#include <map>
#include <string>

#include "build/run_result.hpp"

#include "build/x86link/support/watcom/h/idedll.h"

namespace cb::build::owide {

using tools::Run;

// A tool's IDE entry points (idedll.h's) and what the host needs to know of it.
struct Tool {
    const char* name;   // "x86link": its errors' prefix and the folder scope's name
    const char* noun;   // "linker": "x86link: the linker would not start"
    IDEBool(IDEAPI* init)(IDECBHdl, IDECallBacks*, IDEDllHdl*);
    IDEBool(IDEAPI* pass_info)(IDEDllHdl, IDEInitInfo*);
    void(IDEAPI* fini)(IDEDllHdl);
    int(IDEAPI* run)(IDEDllHdl, const char*, IDEBool*);
    void (*format)(IDECBHdl, const IDEMsgInfo*, char*, size_t, IDEMsgInfoFn);
};

// One run of `tool` with `command` (what follows its name on a command line), in `folder`: the tool's file layer resolves every
// name against the folder, the process's working folder stays as it was. `environment` overrides the process's variables for the
// run. Any number may run at once, each on its own thread.
Run run(const Tool& tool, const std::string& command, const std::filesystem::path& folder,
        const std::map<std::string, std::string>& environment);

}  // namespace cb::build::owide
