// build/tools/compilers.cpp -- see tools.hpp. The host side of the compilers' IDE interface (support/idedll.h), as wcc.exe's
// and wcc386.exe's own driver is (watcom/c/idedrv.c with maindrv.c, STATIC_LINKAGE): init, pass the init info, run once
// with the command line, fini; messages through the same callbacks, formatted by the same IdeMsgFormat (the host is ide_host.cpp, the linker's too).
// Each compiler's entry points carry its prefix (cbnames.h, from generated/common/cbnames.txt, renamed them, so both live in one program).
#include "build/tools.hpp"
#include "build/tools/ide_host.hpp"
#include "core/process.hpp"
#include "own_tools_identity.hpp"
#include "x86cc_identity.hpp"

extern "C" {
#define CB_WCC_ENTRIES(p)                                                                                                      IDEBool IDEAPI p##IDEInitDLL(IDECBHdl cbhdl, IDECallBacks* cb, IDEDllHdl* hdl);                                          IDEBool IDEAPI p##IDEPassInitInfo(IDEDllHdl hdl, IDEInitInfo* info);                                                     void IDEAPI p##IDEFiniDLL(IDEDllHdl hdl);                                                                                int IDEAPI p##IDERunYourSelf(IDEDllHdl hdl, const char* opts, IDEBool* fatalerr);                                        void p##IdeMsgFormat(IDECBHdl hdl, const IDEMsgInfo* info, char* buffer, size_t len, IDEMsgInfoFn displayer);       void IDEAPI p##IDEFreeRun(IDEDllHdl hdl);
CB_WCC_ENTRIES(wcci86_)
CB_WCC_ENTRIES(wcc386_)
}
// the bodies the next compiles take from their caller (front/stmt/cstmt.cpp: L2Statement)
extern "C" void wcci86_L2SetBodies(cb::build::x86cc::BodySource* bodies);
extern "C" void wcc386_L2SetBodies(cb::build::x86cc::BodySource* bodies);

namespace cb::build::tools {

using x86cc::BodySource;

namespace {

struct Program {
    owide::Tool tool;
    void (*set_bodies)(BodySource*);   // the bodies the caller gives for the next compiles (null: none)
};

const Program& tool_of(Compiler wanted) {
    static const Program i86{{"x86cc", "compiler", &wcci86_IDEInitDLL, &wcci86_IDEPassInitInfo, &wcci86_IDEFiniDLL,
                               &wcci86_IDERunYourSelf, &wcci86_IdeMsgFormat, &wcci86_IDEFreeRun, true},
                              &wcci86_L2SetBodies};
    static const Program i386{{"x86cc", "compiler", &wcc386_IDEInitDLL, &wcc386_IDEPassInitInfo, &wcc386_IDEFiniDLL,
                                &wcc386_IDERunYourSelf, &wcc386_IdeMsgFormat, &wcc386_IDEFreeRun, true},
                               &wcc386_L2SetBodies};
    // (the runs kept go with the program)
    static const struct Free {
        const Program& a;
        const Program& b;
        ~Free() {
            for (const Program* c : {&a, &b})
                for (const IDEDllHdl run : c->tool.spares) c->tool.free_run(run);
        }
    } freer{i86, i386};
    (void)freer;
    return wanted == Compiler::I86 ? i86 : i386;
}

}  // namespace

bool available() { return true; }

std::string_view compilers_identity() { return CB_X86CC_IDENTITY; }
std::string_view own_compiler_identity() { return CB_OWN_COMPILER_IDENTITY; }
std::string_view own_linker_identity() { return CB_OWN_LINKER_IDENTITY; }
std::string_view own_assembler_identity() { return CB_OWN_ASSEMBLER_IDENTITY; }

Run compile(Compiler wanted, const std::vector<std::string>& args, const std::filesystem::path& folder, const Environment& environment,
            BodySource* bodies) {
    const Program& c = tool_of(wanted);
    // the command line the program would have after its own name (maindrv.c: _bgetcmd); the caller's bodies are given for this
    // compile only
    return owide::run(c.tool, process::command_line(args), folder, environment,
                      [&] { c.set_bodies(bodies); }, [&] { c.set_bodies(nullptr); });
}

}  // namespace cb::build::tools
