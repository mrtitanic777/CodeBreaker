// Worker.exe: a program opened and its functions decompiled in this process's own kernel.
#include "WorkerProgram.hpp"
#include "WorkerRequests.hpp"

#include "CbDecompiler.h"
#include "CodeBreaker.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <set>
#include <sstream>
#include <string>

namespace {

// The program open now; opening another closes it.
class OpenProgram {
public:
    OpenProgram() = default;
    OpenProgram(const OpenProgram&) = delete;
    OpenProgram& operator=(const OpenProgram&) = delete;
    ~OpenProgram() { Close(); }

    bool Open(std::uint32_t options, std::uint32_t longest, const std::string& path) {
        Close();
        std::ifstream file(std::filesystem::path(std::u8string(path.begin(), path.end())));
        const std::string description((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        if (description.empty()) {
            return false;
        }
        CbProgramRequest request{};
        request.size = sizeof request;
        request.options = options;
        request.maxInstructions = longest;
        request.objectFlags = CB_OBJECT_UNIQUE_NAME;
        request.name = "worker";
        request.description = description.data();
        request.descriptionSize = description.size();
        return CB_SUCCEEDED(DcOpenProgram(&request, &handle_, nullptr, 0));
    }

    CbHandle Handle() const { return handle_; }

private:
    void Close() {
        if (handle_ != CB_INVALID_HANDLE) {
            ObCloseHandle(handle_);
            handle_ = CB_INVALID_HANDLE;
        }
    }

    CbHandle handle_ = CB_INVALID_HANDLE;
};

CbStatus Decompiled(CbHandle program, std::uint32_t index, std::string& text) {
    size_t required = 0;
    text.resize(std::max<std::size_t>(text.capacity(), 4096));
    CbStatus status = DcDecompileFunction(program, index, text.data(), text.size(), &required);
    if (status == CB_STATUS_BUFFER_TOO_SMALL) {
        text.resize(required);
        status = DcDecompileFunction(program, index, text.data(), text.size(), &required);
    }
    if (CB_SUCCEEDED(status)) {
        text.resize(required - 1);
    }
    return status;
}

void DecompileFunctions(CbHandle program, const std::set<std::uint64_t>& wanted, std::ostream& answers) {
    CbFunctionInfo function{};
    function.size = sizeof function;
    std::string text;
    for (std::uint32_t index = 0; CB_SUCCEEDED(DcEnumerateFunctions(program, index, &function)); ++index) {
        if (!wanted.contains(function.address)) {
            continue;
        }
        answers << "at " << std::hex << function.address << std::dec << '\n' << std::flush;
        CbStatus status = Decompiled(program, index, text);
        if (CB_FAILED(status)) {  // a crash can come from what was analysed before it: once more, on a new analysis
            status = Decompiled(program, index, text);
        }
        if (CB_FAILED(status)) {
            answers << "lost\n" << std::flush;
            continue;
        }
        if (!text.empty() && text.back() != '\n') {
            text += '\n';
        }
        answers << "text " << std::count(text.begin(), text.end(), '\n') << '\n' << text << std::flush;
    }
}

}  // namespace

void AnswerRequests(std::istream& requests, std::ostream& answers) {
    OpenProgram program;
    std::string line;
    while (std::getline(requests, line)) {
        std::istringstream words(line);
        std::string request;
        words >> request;
        if (request == "open") {
            std::uint32_t options = 0, longest = 0;
            std::string path;
            words >> options >> longest;
            words.get();
            std::getline(words, path);
            answers << (program.Open(options, longest, path) ? "opened\n" : "refused\n") << std::flush;
        } else if (request == "decompile" && program.Handle() != CB_INVALID_HANDLE) {
            std::set<std::uint64_t> wanted;
            for (std::string address; words >> address;) {
                wanted.insert(std::strtoull(address.c_str(), nullptr, 16));
            }
            DecompileFunctions(program.Handle(), wanted, answers);
            answers << "done\n" << std::flush;
        } else {
            answers << "refused\n" << std::flush;
        }
    }
}

int WorkerProgram(int count, char** arguments) {
    if (count != 4) {
        std::fprintf(stderr, "Worker.exe is started by CodeBreaker\n");
        return 2;
    }
    const std::uint64_t memory = std::strtoull(arguments[2], nullptr, 10) << 20;
    const auto seconds = static_cast<std::uint32_t>(std::strtoul(arguments[3], nullptr, 10));
    if (CB_FAILED(KeInitialize()) || CB_FAILED(DcInitialize(arguments[1], memory, seconds))) {
        std::fprintf(stderr, "Worker.exe: the kernel does not start\n");
        return 1;
    }
    std::ios::sync_with_stdio(false);
    AnswerRequests(std::cin, std::cout);
    KeShutdown();
    return 0;
}
