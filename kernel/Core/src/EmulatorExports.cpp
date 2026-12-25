// Core.dll's Em functions (CbEmulator.h). The object manager's lock is held only to find the machine, never while it runs.
#include "CbEmulator.h"
#include "ExportGate.hpp"

#include "core/crash_guard.hpp"

#include <algorithm>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using cb::decompile::sleigh::Emulator;

void Tell(std::string_view why, char* reason, size_t reasonSize) {
    if (reason != nullptr && reasonSize != 0) {
        const size_t length = std::min(why.size(), reasonSize - 1);
        std::memcpy(reason, why.data(), length);
        reason[length] = '\0';
    }
}

// Runs `operation` on the machine of a handle, with only that machine's lock held.
template <typename Operation>
CbStatus WithMachine(CbHandle handle, Operation operation) {
    return Core::WithManager([&](Core::ObjectManager& manager) -> CbStatus {
        std::shared_ptr<Core::OpenedMachine> machine;
        const CbStatus status = manager.FindMachine(handle, machine);
        if (CB_FAILED(status)) {
            return status;
        }
        std::lock_guard guard(machine->lock);
        return machine->hasCrashed ? CB_STATUS_UNHANDLED_EXCEPTION : operation(*machine);
    });
}

// `operation()`; false when it crashed.
template <typename Operation>
bool Survives(Operation operation) {
    return cb::run_guarded([](void* context) { (*static_cast<Operation*>(context))(); }, &operation) == 0;
}

bool IsRequest(const CbMachineRequest* request) {
    if (request == nullptr || request->size != sizeof(CbMachineRequest) || request->name == nullptr ||
        request->description == nullptr || (request->variables == nullptr && request->variableCount != 0)) {
        return false;
    }
    return std::all_of(request->variables, request->variables + request->variableCount,
                       [](const CbMachineVariable& variable) { return variable.name != nullptr; });
}

// The machine's memory; the engine throws a runtime_error for a space the description does not have.
template <typename Operation>
CbStatus WithSpace(const char* space, Operation operation) {
    try {
        operation(space == nullptr ? std::string_view() : std::string_view(space));
        return CB_STATUS_SUCCESS;
    } catch (const std::runtime_error&) {
        return CB_STATUS_NOT_FOUND;
    }
}

uint32_t EndOf(Emulator::Status status) {
    switch (status) {
        case Emulator::Status::Ok: return CB_MACHINE_RAN;
        case Emulator::Status::Stopped: return CB_MACHINE_AT_STOP;
        case Emulator::Status::BadInstruction: return CB_MACHINE_BAD_INSTRUCTION;
        case Emulator::Status::Error: break;
    }
    return CB_MACHINE_FAILED;
}

}  // namespace

extern "C" CbStatus CB_CALL EmOpenMachine(const CbMachineRequest* request, CbHandle* machine, char* reason, size_t reasonSize) {
    Tell("", reason, reasonSize);
    if (!IsRequest(request) || machine == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return Core::WithManager([&](Core::ObjectManager& manager) -> CbStatus {
        const char* const path = request->description;
        const std::filesystem::path description(std::u8string(path, path + std::strlen(path)));
        std::vector<std::pair<std::string, int>> variables;
        for (uint32_t i = 0; i < request->variableCount; ++i) {
            variables.emplace_back(request->variables[i].name, request->variables[i].value);
        }
        std::shared_ptr<Core::OpenedMachine> opened;
        try {
            if (!Survives([&] { opened = std::make_shared<Core::OpenedMachine>(description, variables); })) {
                Tell("reading the description crashed", reason, reasonSize);
                return CB_STATUS_UNHANDLED_EXCEPTION;
            }
        } catch (const std::runtime_error& error) {
            Tell(error.what(), reason, reasonSize);
            return CB_STATUS_FILE_NOT_FOUND;
        }
        return manager.OpenMachine(request->name, std::move(opened), request->objectFlags, *machine);
    });
}

extern "C" CbStatus CB_CALL EmQueryMachine(CbHandle machine, CbMachineInfo* info) {
    if (info == nullptr || info->size != sizeof(CbMachineInfo)) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithMachine(machine, [&](Core::OpenedMachine& opened) {
        info->registerCount = static_cast<uint32_t>(opened.processor.registers().size());
        info->programCounter = opened.processor.pc();
        info->stepCount = opened.processor.steps();
        return CB_STATUS_SUCCESS;
    });
}

extern "C" CbStatus CB_CALL EmEnumerateRegisters(CbHandle machine, uint32_t index, CbRegisterInfo* info) {
    if (info == nullptr || info->size != sizeof(CbRegisterInfo)) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithMachine(machine, [&](Core::OpenedMachine& opened) {
        const auto& registers = opened.processor.registers();
        if (index >= registers.size()) {
            return CB_STATUS_NO_MORE_ENTRIES;
        }
        info->byteCount = registers[index].size;
        info->name = registers[index].name.c_str();
        return CB_STATUS_SUCCESS;
    });
}

extern "C" CbStatus CB_CALL EmReadRegister(CbHandle machine, const char* name, uint64_t* value) {
    if (name == nullptr || value == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithMachine(machine, [&](Core::OpenedMachine& opened) {
        if (!opened.processor.hasReg(name)) {
            return CB_STATUS_NOT_FOUND;
        }
        *value = opened.processor.reg(name);
        return CB_STATUS_SUCCESS;
    });
}

extern "C" CbStatus CB_CALL EmWriteRegister(CbHandle machine, const char* name, uint64_t value) {
    if (name == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithMachine(machine, [&](Core::OpenedMachine& opened) {
        if (!opened.processor.hasReg(name)) {
            return CB_STATUS_NOT_FOUND;
        }
        opened.processor.setReg(name, value);
        return CB_STATUS_SUCCESS;
    });
}

extern "C" CbStatus CB_CALL EmSetProgramCounter(CbHandle machine, uint64_t address) {
    return WithMachine(machine, [&](Core::OpenedMachine& opened) {
        opened.processor.setPc(address);
        return CB_STATUS_SUCCESS;
    });
}

extern "C" CbStatus CB_CALL EmReadMemory(CbHandle machine, const char* space, uint64_t address, void* buffer, size_t size) {
    if (buffer == nullptr && size != 0) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithMachine(machine, [&](Core::OpenedMachine& opened) {
        return WithSpace(space, [&](std::string_view name) {
            opened.processor.read(address, static_cast<std::uint8_t*>(buffer), size, name);
        });
    });
}

extern "C" CbStatus CB_CALL EmWriteMemory(CbHandle machine, const char* space, uint64_t address, const void* bytes, size_t size) {
    if (bytes == nullptr && size != 0) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithMachine(machine, [&](Core::OpenedMachine& opened) {
        return WithSpace(space, [&](std::string_view name) {
            opened.processor.write(address, static_cast<const std::uint8_t*>(bytes), size, name);
        });
    });
}

extern "C" CbStatus CB_CALL EmRunMachine(CbHandle machine, CbMachineRun* run, char* reason, size_t reasonSize) {
    Tell("", reason, reasonSize);
    if (run == nullptr || run->size != sizeof(CbMachineRun) || (run->stops == nullptr && run->stopCount != 0)) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithMachine(machine, [&](Core::OpenedMachine& opened) -> CbStatus {
        Emulator& processor = opened.processor;
        for (uint32_t i = 0; i < run->stopCount; ++i) {
            processor.addStop(run->stops[i]);
        }
        Emulator::RunResult result;
        try {
            if (!Survives([&] { result = processor.run(run->maximumSteps); })) {
                opened.hasCrashed = true;
                Tell("the machine crashed", reason, reasonSize);
                return CB_STATUS_UNHANDLED_EXCEPTION;
            }
        } catch (...) {
            processor.clearStops();
            throw;
        }
        processor.clearStops();
        run->stepCount = result.steps;
        run->end = EndOf(result.status);
        if (run->end == CB_MACHINE_FAILED) {
            Tell(processor.lastError(), reason, reasonSize);
        }
        return CB_STATUS_SUCCESS;
    });
}

extern "C" CbStatus CB_CALL EmSetTraceRoutine(CbHandle machine, CbMachineTraceRoutine routine, void* context) {
    return WithMachine(machine, [&](Core::OpenedMachine& opened) {
        Emulator::Trace trace;
        if (routine != nullptr) {
            trace = [routine, context](std::uint64_t address, const Emulator&) { routine(context, address); };
        }
        opened.processor.onTrace(std::move(trace));
        return CB_STATUS_SUCCESS;
    });
}

extern "C" CbStatus CB_CALL EmSetMemoryRoutines(CbHandle machine, CbMachineReadRoutine read, CbMachineWriteRoutine write,
                                                void* context) {
    return WithMachine(machine, [&](Core::OpenedMachine& opened) {
        Emulator::ReadHook onRead;
        Emulator::WriteHook onWrite;
        // (a space's name is short: the string holds it without asking for memory)
        if (read != nullptr) {
            onRead = [read, context](std::string_view space, std::uint64_t address, unsigned size, std::uint64_t& value) {
                return read(context, std::string(space).c_str(), address, size, &value) != 0;
            };
        }
        if (write != nullptr) {
            onWrite = [write, context](std::string_view space, std::uint64_t address, unsigned size, std::uint64_t value) {
                return write(context, std::string(space).c_str(), address, size, value) != 0;
            };
        }
        opened.processor.onRead(std::move(onRead));
        opened.processor.onWrite(std::move(onWrite));
        return CB_STATUS_SUCCESS;
    });
}
