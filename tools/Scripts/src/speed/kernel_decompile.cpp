// kernel_decompile -- decompiler.exe's work done by Core.dll (docs/development/speed.md). Built by kernel_decompile.cmd.
//   kernel_decompile <description> <threads>     every function's C on standard output, as decompiler.exe writes it, and on standard
//                                                error what each step took. CB_LANGUAGES, CB_STRUCTS, CB_L2 and CB_FRAME16 as for decompiler.exe.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <fstream>
#include <io.h>
#include <iterator>
#include <string>

#include "CbDecompiler.h"

namespace {

double since(std::chrono::steady_clock::time_point from) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count();
}

bool on(const char* name) {
    const char* value = std::getenv(name);
    return value != nullptr && std::atoi(value) != 0;
}

int failed(const char* what, CbStatus status, const char* why = "") {
    std::fprintf(stderr, "%s: %08x %s\n", what, static_cast<unsigned>(status), why);
    return 1;
}

}  // namespace

int main(int argc, char** argv) {
    const char* languages = std::getenv("CB_LANGUAGES");
    if (argc < 3 || languages == nullptr) return failed("usage: kernel_decompile <description> <threads>, with CB_LANGUAGES", 0);
    std::ifstream in(argv[1]);
    const std::string description((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    auto from = std::chrono::steady_clock::now();
    CbStatus status = KeInitialize();
    if (CB_SUCCEEDED(status)) status = DcInitialize(languages, std::uint64_t{16} << 30, 60);
    if (CB_FAILED(status)) return failed("start", status);
    const double start = since(from);
    from = std::chrono::steady_clock::now();
    CbProgramRequest request{};
    request.size = sizeof request;
    request.options = (on("CB_STRUCTS") ? CB_PROGRAM_STRUCTURES : 0) | (on("CB_L2") ? CB_PROGRAM_L2 : 0) | (on("CB_FRAME16") ? CB_PROGRAM_FRAME16 : 0);
    request.name = "program";
    request.description = description.data();
    request.descriptionSize = description.size();
    CbHandle program = CB_INVALID_HANDLE;
    char reason[400];
    status = DcOpenProgram(&request, &program, reason, sizeof reason);
    if (CB_FAILED(status)) return failed("open", status, reason);
    const double open = since(from);
    CbProgramInfo info{};
    info.size = sizeof info;
    DcQueryProgram(program, &info);
    // The same function twice, its C forgotten between: the first call sets an analysis up, the second finds it ready
    double first = 0, again = 0, kept = 0;
    std::string text(1 << 20, '\0');
    std::size_t required = 0;
    const auto one = [&](std::uint32_t index) {
        CbStatus made = DcDecompileFunction(program, index, text.data(), text.size(), &required);
        if (made == CB_STATUS_BUFFER_TOO_SMALL) {
            text.resize(required);
            made = DcDecompileFunction(program, index, text.data(), text.size(), &required);
        }
        return made;
    };
    if (info.functionCount != 0) {
        from = std::chrono::steady_clock::now();
        one(info.functionCount / 2);
        first = since(from);
        DcDiscardResults(program);
        from = std::chrono::steady_clock::now();
        one(info.functionCount / 2);
        again = since(from);
        from = std::chrono::steady_clock::now();
        one(info.functionCount / 2);
        kept = since(from);
        DcDiscardResults(program);
    }
    from = std::chrono::steady_clock::now();
    status = DcDecompileProgram(program, static_cast<std::uint32_t>(std::atoi(argv[2])));
    if (CB_FAILED(status)) return failed("decompile", status);
    const double all = since(from);
    for (std::uint32_t i = 0; i < info.functionCount; ++i) {
        status = one(i);
        if (CB_FAILED(status)) return failed("function", status);
        std::fwrite(text.data(), 1, required - 1, stdout);
    }
    std::fprintf(stderr, "start %.1f ms, open %.1f ms, one function: first %.1f ms, again %.1f ms, kept %.3f ms; all %u functions %.1f ms\n", start,
                 open, first, again, kept, info.functionCount, all);
    ObCloseHandle(program);
    return 0;
}
