// Core.dll's Dc functions (CbDecompiler.h). The object manager's lock is held only to find the program, never while it is
// decompiled.
#include "CbDecompiler.h"
#include "CbPlatform.h"
#include "ExportGate.hpp"
#include "OpenedProgram.hpp"

#include "decompile/engine/governor.hh"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <istream>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>

namespace {

std::mutex startLock;
std::atomic<bool> started{false};

constexpr unsigned MostThreads = 64;
constexpr std::uint32_t AllOptions = CB_PROGRAM_STRUCTURES | CB_PROGRAM_L2 | CB_PROGRAM_FRAME16;

void Tell(const std::string& why, char* reason, size_t reasonSize) {
    if (reason != nullptr && reasonSize != 0) {
        const size_t length = std::min(why.size(), reasonSize - 1);
        std::memcpy(reason, why.data(), length);
        reason[length] = '\0';
    }
}

// Runs `operation` on the program of a handle, with no lock held.
template <typename Operation>
CbStatus WithProgram(CbHandle handle, Operation operation) {
    return Core::WithManager([&](Core::ObjectManager& manager) {
        std::shared_ptr<Core::OpenedProgram> program;
        const CbStatus status = manager.FindProgram(handle, program);
        return CB_FAILED(status) ? status : operation(*program);
    });
}

}  // namespace

extern "C" CbStatus CB_CALL DcInitialize(const char* languages, uint64_t memoryLimit, uint32_t secondsPerFunction) {
    if (languages == nullptr || memoryLimit == 0 || memoryLimit > INT64_MAX || secondsPerFunction == 0) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return Core::WithManager([&](Core::ObjectManager&) -> CbStatus {
        std::lock_guard guard(startLock);
        if (started) {
            return CB_STATUS_SUCCESS;
        }
        std::string error;
        if (!decompiler_session::start(languages, error)) {
            return CB_STATUS_FILE_NOT_FOUND;
        }
        // (the governor's thread runs in this DLL until the process ends)
        const CbStatus kept = CbPlatform_KeepModuleLoaded(reinterpret_cast<const void*>(&DcInitialize));
        if (CB_FAILED(kept)) {
            return kept;
        }
        governor::set_up_in_kernel(static_cast<long long>(memoryLimit), secondsPerFunction * 1000LL);
        started = true;
        return CB_STATUS_SUCCESS;
    });
}

extern "C" CbStatus CB_CALL DcOpenProgram(const CbProgramRequest* request, CbHandle* program, char* reason, size_t reasonSize) {
    Tell("", reason, reasonSize);
    if (request == nullptr || request->size != sizeof(CbProgramRequest) || request->name == nullptr ||
        request->description == nullptr || program == nullptr || (request->options & ~AllOptions) != 0) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return Core::WithManager([&](Core::ObjectManager& manager) -> CbStatus {
        if (!started) {
            return CB_STATUS_NOT_INITIALIZED;
        }
        decompiler_session::Options options;
        options.structs = (request->options & CB_PROGRAM_STRUCTURES) != 0;
        options.l2 = (request->options & CB_PROGRAM_L2) != 0;
        options.frame16 = (request->options & CB_PROGRAM_FRAME16) != 0;
        if (request->maxInstructions != 0) {
            options.max_instructions = request->maxInstructions;
        }
        std::istringstream lines(std::string(request->description, request->descriptionSize));
        std::string error;
        auto read = decompiler_session::read(lines, request->name, {}, options, error);
        if (read == nullptr) {
            Tell(error, reason, reasonSize);
            return CB_STATUS_INVALID_IMAGE_FORMAT;
        }
        return manager.OpenProgram(request->name, std::make_shared<Core::OpenedProgram>(std::move(read)),
                                   request->objectFlags, *program);
    });
}

extern "C" CbStatus CB_CALL DcQueryProgram(CbHandle program, CbProgramInfo* info) {
    if (info == nullptr || info->size != sizeof(CbProgramInfo)) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithProgram(program, [&](Core::OpenedProgram& opened) {
        info->functionCount = static_cast<uint32_t>(opened.Functions().count());
        info->decompiledCount = static_cast<uint32_t>(opened.DecompiledCount());
        info->analysisCount = static_cast<uint32_t>(opened.AnalysisCount());
        return CB_STATUS_SUCCESS;
    });
}

extern "C" CbStatus CB_CALL DcEnumerateFunctions(CbHandle program, uint32_t index, CbFunctionInfo* function) {
    if (function == nullptr || function->size != sizeof(CbFunctionInfo)) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithProgram(program, [&](Core::OpenedProgram& opened) {
        if (index >= opened.Functions().count()) {
            return CB_STATUS_NO_MORE_ENTRIES;
        }
        *function = CbFunctionInfo{};
        function->size = sizeof(CbFunctionInfo);
        function->address = opened.Functions().address(index);
        const std::string& name = opened.Functions().name(index);
        std::memcpy(function->name, name.data(), std::min(name.size(), sizeof function->name - 1));
        return CB_STATUS_SUCCESS;
    });
}

extern "C" CbStatus CB_CALL DcDecompileFunction(CbHandle program, uint32_t index, char* text, size_t capacity,
                                                size_t* required) {
    if (required == nullptr || (text == nullptr && capacity != 0)) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithProgram(program, [&](Core::OpenedProgram& opened) {
        if (index >= opened.Functions().count()) {
            return CB_STATUS_NO_MORE_ENTRIES;
        }
        const auto made = opened.Decompile(index);
        *required = made->size() + 1;
        if (capacity < *required) {
            return CB_STATUS_BUFFER_TOO_SMALL;
        }
        std::memcpy(text, made->c_str(), *required);
        return CB_STATUS_SUCCESS;
    });
}

extern "C" CbStatus CB_CALL DcDecompileProgram(CbHandle program, uint32_t threads) {
    if (threads > MostThreads) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithProgram(program, [&](Core::OpenedProgram& opened) {
        opened.DecompileAll(threads != 0 ? threads : std::clamp(std::thread::hardware_concurrency(), 1u, MostThreads));
        return CB_STATUS_SUCCESS;
    });
}

extern "C" CbStatus CB_CALL DcDiscardResults(CbHandle program) {
    return WithProgram(program, [](Core::OpenedProgram& opened) {
        opened.Discard();
        return CB_STATUS_SUCCESS;
    });
}
