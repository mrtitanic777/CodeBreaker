// build/owide/Windows/ide_host.cpp -- see ide_host.hpp.
#include "build/owide/Windows/ide_host.hpp"


#include <cctype>
#include <chrono>
#include <cstring>
#include <optional>
#include <utility>

#include "build/tool_folder_scope.hpp"
#include "core/error.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"
#include "core/text.hpp"

namespace cb::build::owide {

namespace stdfs = std::filesystem;

namespace {

// What one run gathers, and the environment it sees. The host's handle (IDECBHdl) is this: the tool hands it back in every
// callback.
struct Host {
    Run run;
    std::map<std::string, std::string> environment;
    std::string held;   // the value GetInfo hands back (it must outlive the call)
    const Tool* tool = nullptr;
};
Host& host_of(IDECBHdl hdl) { return *static_cast<Host*>(hdl); }

IDEBool IDEAPI print_message(IDECBHdl hdl, const char* message) {
    Host& h = host_of(hdl);
    h.run.err += message;
    h.run.err += '\n';
    return false;
}

IDEBool IDEAPI print_with_crlf(IDECBHdl hdl, const char* message) {
    host_of(hdl).run.err += message;
    return false;
}

IDEBool IDEAPI print_with_info(IDECBHdl hdl, IDEMsgInfo* info) {
    Host& h = host_of(hdl);
    char text[512];
    h.tool->format(hdl, info, text, sizeof(text), &print_with_info);
    switch (info->severity) {   // as the drivers: banner, debug and plain notes on stdout; the rest on stderr
        case IDEMSGSEV_BANNER:
        case IDEMSGSEV_DEBUG:
        case IDEMSGSEV_NOTE_MSG: h.run.out += text; h.run.out += '\n'; break;
        default: h.run.err += text; h.run.err += '\n'; break;
    }
    return false;
}

IDEBool IDEAPI progress_message(IDECBHdl, const char*) { return false; }

IDEBool IDEAPI get_info(IDECBHdl hdl, IDEInfoType type, IDEGetInfoWParam extra, IDEGetInfoLParam lparam) {
    if (type != IDE_GET_ENV_VAR) return true;
    Host& h = host_of(hdl);
    const std::optional<std::string> value = environment_value(h.environment, reinterpret_cast<const char*>(extra));
    auto* out = reinterpret_cast<const char**>(lparam);
    if (!value) {
        *out = nullptr;
        return true;
    }
    h.held = *value;
    *out = h.held.c_str();
    return false;
}

// Zeroes the stack below the caller: the frames of the compiler that follow start on zeros, as a new process's do.
#if defined(_MSC_VER)
__declspec(noinline)
#else
__attribute__((noinline))
#endif
void clear_stack() {
    volatile char pad[256 * 1024];
    for (std::size_t i = 0; i < sizeof(pad); i += 64) std::memset(const_cast<char*>(pad) + i, 0, 64);
}

}  // namespace

std::optional<std::string> environment_value(const std::map<std::string, std::string>& environment, const std::string& name) {
    std::optional<std::string> value;
    const std::string wanted = text::lower(name);
    for (const auto& [k, v] : environment) {
        if (text::lower(k) == wanted) value = v;
    }
    if (!value) value = env::inherited(name);
    return value;
}

Run run(const Tool& tool, const std::string& command, const stdfs::path& folder,
        const std::map<std::string, std::string>& environment, const std::function<void()>& before_run,
        const std::function<void()>& after_run) {
    Host host;
    host.environment = environment;
    host.tool = &tool;

    IDECallBacks callbacks{};
    callbacks.PrintMessage = &print_message;
    callbacks.PrintWithCRLF = &print_with_crlf;
    callbacks.PrintWithInfo = &print_with_info;
    callbacks.GetInfo = &get_info;
    callbacks.ProgressMessage = &progress_message;

    if (tool.fresh_stack) clear_stack();   // (what a compile reads from a frame it never wrote is zero, as on a new process's stack)

    // (the tool opens its files relative to the folder of this run: its file layer resolves every name against it, the
    // process's working folder stays as it was, for the other threads)
    const tool_folder::Scope in(tool_folder::folder_text(folder, tool.name));
    IDEDllHdl dll = nullptr;   // (a run kept from a compile that ended, if there is one)
    if (tool.free_run != nullptr) {
        const std::lock_guard guard(tool.spares_mutex);
        if (!tool.spares.empty()) {
            dll = tool.spares.back();
            tool.spares.pop_back();
        }
    }
    // (the tool's state, every variable that was a global or a static of it, is made new by IDEInitDLL: the handle it returns
    // names it, and IDEFiniDLL frees it)
    if (tool.init(&host, &callbacks, &dll)) throw Error(std::string(tool.name) + ": the " + tool.noun + " would not start");
    struct Fini {
        const Tool& tool;
        IDEDllHdl hdl;
        ~Fini() { end(); }
        void end() {
            const IDEDllHdl ended = std::exchange(hdl, nullptr);
            if (ended == nullptr) return;
            tool.fini(ended);
            if (tool.free_run == nullptr) return;
            {   // (IDEFiniDLL gave the run back new: it is a later compile's)
                const std::lock_guard guard(tool.spares_mutex);
                if (tool.spares.size() < Tool::kMaxSpares) {
                    tool.spares.push_back(ended);
                    return;
                }
            }
            tool.free_run(ended);
        }
    } fini{tool, dll};
    IDEInitInfo info{};
    info.ver = IDE_CUR_INFO_VER;   // as the drivers pass it (idedrv.c), its output never a console here
    info.ignore_env = 0;
    info.cmd_line_has_files = 1;
    info.console_output = 0;
    if (tool.pass_info(dll, &info)) throw Error(std::string(tool.name) + ": the " + tool.noun + " refused its settings");
    IDEBool fatal = 0;
    struct Given {   // what the caller hands over, for this run only
        const std::function<void()>& after;
        bool given;
        ~Given() {
            if (given && after) after();
        }
    } given{after_run, static_cast<bool>(before_run)};
    if (before_run) before_run();
    const int runcode = tool.run(dll, command.c_str(), &fatal);
    fini.end();
    host.run.exit_code = (fatal || runcode != 0) ? 1 : 0;   // maindrv.c: EXIT_SUCCESS only for IDEDRV_SUCCESS
    return std::move(host.run);
}

void install(const char* choice, std::vector<std::pair<std::string, RunFn>> programs) {
    process::add_in_process([choice, programs = std::move(programs)](const process::ProcessSpec& spec) -> std::optional<process::ProcessResult> {
        std::string program = stdfs::path(spec.argv[0]).filename().string();
        for (char& ch : program) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        const RunFn* fn = nullptr;
        for (const auto& [name, f] : programs)
            if (program == name) fn = &f;
        if (fn == nullptr) return std::nullopt;
        if (const auto pick = env::get(choice); pick && *pick == "exe") return std::nullopt;
        const auto started = std::chrono::steady_clock::now();
        const Run r = (*fn)(std::vector<std::string>(spec.argv.begin() + 1, spec.argv.end()),
                            spec.cwd ? *spec.cwd : stdfs::current_path(), spec.env);
        process::ProcessResult out;
        out.exit_code = static_cast<std::uint32_t>(r.exit_code);
        out.out.assign(r.out.begin(), r.out.end());
        out.err.assign(r.err.begin(), r.err.end());
        out.elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started);
        return out;
    });
}

}  // namespace cb::build::owide
