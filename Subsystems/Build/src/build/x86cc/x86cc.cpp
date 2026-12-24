// build/x86cc/x86cc.cpp -- see x86cc.hpp. The host side of the compilers' IDE interface (support/idedll.h), as wcc.exe's
// and wcc386.exe's own driver is (watcom/c/idedrv.c with maindrv.c, STATIC_LINKAGE): init, pass the init info, run once
// with the command line, fini; messages through the same callbacks, formatted by the same IdeMsgFormat (the host is build/owide/ide_host.cpp, the linker's too). Each compiler's
// entry points carry its prefix (cbnames.h, from generated/common/cbnames.txt, renamed them, so both live in this program).
#include "build/x86cc/x86cc.hpp"

#include <mutex>

#ifdef _WIN32
#include "build/owide/Windows/ide_host.hpp"
#endif
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"
#if defined(_WIN32)
#include "x86cc_identity.hpp"
#endif

#ifdef _WIN32
extern "C" {
#define CB_WCC_ENTRIES(p)                                                                                                      IDEBool IDEAPI p##IDEInitDLL(IDECBHdl cbhdl, IDECallBacks* cb, IDEDllHdl* hdl);                                          IDEBool IDEAPI p##IDEPassInitInfo(IDEDllHdl hdl, IDEInitInfo* info);                                                     void IDEAPI p##IDEFiniDLL(IDEDllHdl hdl);                                                                                int IDEAPI p##IDERunYourSelf(IDEDllHdl hdl, const char* opts, IDEBool* fatalerr);                                        void p##IdeMsgFormat(IDECBHdl hdl, const IDEMsgInfo* info, char* buffer, size_t len, IDEMsgInfoFn displayer);       void IDEAPI p##IDEFreeRun(IDEDllHdl hdl);
CB_WCC_ENTRIES(wcci86_)
CB_WCC_ENTRIES(wcc386_)
}
// the bodies the next compiles take from their caller (front/stmt/cstmt.cpp: L2Statement)
extern "C" void wcci86_L2SetBodies(cb::build::x86cc::BodySource* bodies);
extern "C" void wcc386_L2SetBodies(cb::build::x86cc::BodySource* bodies);
#endif

namespace cb::build::x86cc {

namespace stdfs = std::filesystem;

#ifdef _WIN32

namespace {

std::mutex& the_lock() {
    static std::mutex m;
    return m;
}

struct Compiler {
    owide::Tool tool;
    void (*set_bodies)(BodySource*);   // the bodies the caller gives for the next compiles (null: none)
};

const Compiler& compiler(Target t) {
    static const Compiler i86{{"x86cc", "compiler", &wcci86_IDEInitDLL, &wcci86_IDEPassInitInfo, &wcci86_IDEFiniDLL,
                               &wcci86_IDERunYourSelf, &wcci86_IdeMsgFormat, &wcci86_IDEFreeRun, true},
                              &wcci86_L2SetBodies};
    static const Compiler i386{{"x86cc", "compiler", &wcc386_IDEInitDLL, &wcc386_IDEPassInitInfo, &wcc386_IDEFiniDLL,
                                &wcc386_IDERunYourSelf, &wcc386_IdeMsgFormat, &wcc386_IDEFreeRun, true},
                               &wcc386_L2SetBodies};
    // (the runs kept go with the program)
    static const struct Free {
        const Compiler& a;
        const Compiler& b;
        ~Free() {
            for (const Compiler* c : {&a, &b})
                if (c->tool.spare != nullptr) c->tool.free_run(c->tool.spare);
        }
    } freer{i86, i386};
    (void)freer;
    return t == Target::i86 ? i86 : i386;
}

}  // namespace

bool available() { return true; }

std::string_view identity() { return CB_X86CC_IDENTITY; }

Run compile(Target target, const std::vector<std::string>& args, const stdfs::path& folder,
            const std::map<std::string, std::string>& environment, BodySource* bodies) {
    const Compiler& c = compiler(target);
    // the command line the program would have after its own name (maindrv.c: _bgetcmd); the caller's bodies are given for this
    // compile only
    return owide::run(c.tool, the_lock(), process::command_line(args), folder, environment,
                      [&] { c.set_bodies(bodies); }, [&] { c.set_bodies(nullptr); });
}

void install() {
    auto with = [](Target t) {
        return [t](const std::vector<std::string>& args, const stdfs::path& folder, const std::map<std::string, std::string>& env) {
            return compile(t, args, folder, env);
        };
    };
    owide::install("CB_WCC", {{"wcc.exe", with(Target::i86)},
                              {"wcc", with(Target::i86)},
                              {"wcc386.exe", with(Target::i386)},
                              {"wcc386", with(Target::i386)}});
}

#else

bool available() { return false; }

std::string_view identity() { return {}; }

void install() {}

Run compile(Target, const std::vector<std::string>&, const stdfs::path&, const std::map<std::string, std::string>&, BodySource*) {
    throw Error("x86cc: the in-process compilers are built on Windows only");
}

#endif

}  // namespace cb::build::x86cc
