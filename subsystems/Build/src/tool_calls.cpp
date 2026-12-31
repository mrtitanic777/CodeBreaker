// tool_calls.cpp -- see tool_calls.hpp.
#include "tool_calls.hpp"

#include <cctype>
#include <chrono>
#include <new>
#include <optional>

#include "base/kernel.hpp"
#include "core/env.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/process.hpp"

namespace cb::build::tool_calls {

namespace stdfs = std::filesystem;

const Calls& calls() {
    static const Calls found = [] {
        Calls c;
        const DynLib* core = base::kernel::core();
        if (core == nullptr) return c;
        c.query = core->function<decltype(&BdQueryTools)>("BdQueryTools");
        c.compile = core->function<decltype(&BdCompileSource)>("BdCompileSource");
        c.link = core->function<decltype(&BdLinkProgram)>("BdLinkProgram");
        c.run_own_tool = core->function<decltype(&BdRunOwnTool)>("BdRunOwnTool");
        CbBuildInfo info{};
        info.size = sizeof info;
        if (CB_SUCCEEDED(c.query(&info)) && info.isAvailable != 0) {
            c.available = true;
            c.compilers = info.compilers;
            c.own_compiler = info.ownCompiler;
            c.own_linker = info.ownLinker;
            c.own_assembler = info.ownAssembler;
        }
        return c;
    }();
    return found;
}

ToolOutcome run(const char* tool, const std::vector<std::string>& args, const stdfs::path& folder, const Environment& environment,
               const std::function<CbStatus(CbToolRun&)>& call, MemoryFiles* files) {
    if (!calls().available) throw Error(std::string(tool) + ": the build tools are the kernel's (Core.dll), and this program has none with them");
    std::vector<const char*> arguments;
    for (const std::string& arg : args) arguments.push_back(arg.c_str());
    std::vector<CbToolVariable> variables;
    for (const auto& [name, value] : environment) variables.push_back({name.c_str(), value.c_str()});
    std::error_code ec;
    const std::string where = fs::to_text(folder.empty() ? stdfs::current_path(ec) : folder);
    struct Told {
        ToolOutcome done;
        MemoryFiles* files;
    } told{{}, files};
    ToolOutcome& done = told.done;
    std::vector<CbToolFile> given;
    if (files != nullptr)
        for (const auto& [name, bytes] : files->given) given.push_back({name.c_str(), bytes.data(), bytes.size()});
    CbToolRun request{};
    request.size = sizeof request;
    request.argumentCount = static_cast<std::uint32_t>(arguments.size());
    request.arguments = arguments.data();
    request.folder = where.c_str();
    request.variables = variables.data();
    request.variableCount = static_cast<std::uint32_t>(variables.size());
    request.files = given.data();
    request.fileCount = given.size();
    if (files != nullptr && files->keep_object)
        request.wrote = [](void* context, const CbToolFile* file) {
            const auto* bytes = static_cast<const std::uint8_t*>(file->bytes);
            static_cast<Told*>(context)->files->object = Bytes(bytes, bytes + file->size);
        };
    request.context = &told;
    request.text = [](void* context, std::uint32_t stream, const char* text, std::size_t size) {
        ToolOutcome& r = static_cast<Told*>(context)->done;
        (stream == CB_TOOL_OUTPUT ? r.out : r.err).assign(text, size);
    };
    const CbStatus status = call(request);
    if (status == CB_STATUS_NO_MEMORY) throw std::bad_alloc();
    if (status == CB_STATUS_UNHANDLED_EXCEPTION) throw Error(std::string(tool) + ": " + done.err);
    if (CB_FAILED(status)) throw Error(done.err.empty() ? std::string(tool) + ": the kernel refused the run" : done.err);
    done.exit_code = request.exitCode;
    return std::move(done);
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
        if (!calls().available) return std::nullopt;   // (the kernel is loaded by the first run, not by the program's start)
        const auto started = std::chrono::steady_clock::now();
        const ToolOutcome r = (*fn)(std::vector<std::string>(spec.argv.begin() + 1, spec.argv.end()),
                                   spec.cwd ? *spec.cwd : stdfs::current_path(), spec.env);
        process::ProcessResult out;
        out.exit_code = static_cast<std::uint32_t>(r.exit_code);
        out.out.assign(r.out.begin(), r.out.end());
        out.err.assign(r.err.begin(), r.err.end());
        out.elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started);
        return out;
    });
}

}  // namespace cb::build::tool_calls
