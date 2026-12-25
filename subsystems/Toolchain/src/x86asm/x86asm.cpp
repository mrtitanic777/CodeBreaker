// toolchain/x86asm/x86asm.cpp -- see x86asm.hpp: a run of the kernel's assembler (BdAssembleSource, CbBuild.h).
#include "toolchain/x86asm/x86asm.hpp"

#include <cstdint>
#include <exception>
#include <new>
#include <optional>
#include <utility>
#include <vector>

#include "CbBuild.h"
#include "base/kernel.hpp"
#include "core/error.hpp"

namespace cb::build::x86asm {

namespace {

struct Given {
    const Request& request;
    RunResult result;
    Bytes read;                  // what the last read gave
    std::exception_ptr failure;  // what a caller's `read` threw: no exception crosses the kernel
};

std::uint32_t CB_CALL give_file(void* context, const char* name, CbToolFile* file) {
    Given& given = *static_cast<Given*>(context);
    if (given.failure) return 0;
    try {
        std::optional<Bytes> data = given.request.read(name);
        if (!data) return 0;
        given.read = std::move(*data);
    } catch (...) {
        given.failure = std::current_exception();
        return 0;
    }
    file->bytes = given.read.data();
    file->size = given.read.size();
    return 1;
}

void CB_CALL keep_file(void* context, const CbToolFile* file) {
    const auto* const first = static_cast<const std::uint8_t*>(file->bytes);
    static_cast<Given*>(context)->result.files[file->name].assign(first, first + file->size);
}

void CB_CALL keep_text(void* context, std::uint32_t stream, const char* text, std::size_t size) {
    RunResult& result = static_cast<Given*>(context)->result;
    (stream == CB_TOOL_OUTPUT ? result.out : result.err).assign(text, size);
}

}  // namespace

RunResult run(const Request& request, bool text_crlf) {
    static const auto assemble_source = [] {
        const DynLib* const core = base::kernel::core();
        return core == nullptr ? nullptr : core->function<decltype(&BdAssembleSource)>("BdAssembleSource");
    }();
    if (assemble_source == nullptr) throw Error("x86asm: the assembler is the kernel's (Core.dll), and this program has none with it");
    Given given{request, {}, {}, {}};
    std::vector<const char*> arguments;
    for (const std::string& arg : request.args) arguments.push_back(arg.c_str());
    std::vector<CbToolFile> files;
    for (const auto& [name, data] : request.files) files.push_back({name.c_str(), data.data(), data.size()});
    CbToolRun run{};
    run.size = sizeof run;
    run.argumentCount = static_cast<std::uint32_t>(arguments.size());
    run.arguments = arguments.data();
    run.folder = request.cwd.c_str();
    run.text = keep_text;
    run.context = &given;
    CbAssembly assembly{};
    assembly.size = sizeof assembly;
    assembly.hasCrLf = text_crlf ? 1 : 0;
    assembly.files = files.data();
    assembly.fileCount = files.size();
    assembly.read = request.read ? give_file : nullptr;
    assembly.write = keep_file;
    assembly.context = &given;
    const CbStatus status = assemble_source(&run, &assembly);
    if (given.failure) std::rethrow_exception(given.failure);
    if (status == CB_STATUS_NO_MEMORY) throw std::bad_alloc();
    if (CB_FAILED(status)) throw Error("x86asm: " + (given.result.err.empty() ? std::string("the kernel refused the run") : given.result.err));
    given.result.exit = run.exitCode;
    return std::move(given.result);
}

Result assemble(const Request& request) {
    RunResult r = run(request, true);
    Result out;
    out.exit = r.exit;
    out.files = std::move(r.files);
    out.messages = std::move(r.err) + r.out;   // stderr, then stdout
    return out;
}

}  // namespace cb::build::x86asm
