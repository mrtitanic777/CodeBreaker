// sdk/emulate.cpp -- emulate.h over the kernel's machines (Core.dll's Em functions, CbEmulator.h), on the processors' descriptions
// (source/processors), the exact build of a description where there is one.
#include <cstddef>
#include <format>
#include <memory>
#include <new>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "cb/emulate.h"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "files/kernel.hpp"
#include "sdk/runtime.hpp"
#include "source/processors.hpp"

struct cb_cpu {
    const cb::source::processors::Processor* processor = nullptr;
    CbHandle machine = CB_INVALID_HANDLE;
    std::vector<cb_register> registers;   // point into the machine's own list
    cb_cpu_trace_fn trace = nullptr;
    void* trace_user = nullptr;
    cb_cpu_write_fn watch = nullptr;
    void* watch_user = nullptr;
    ~cb_cpu();
};

namespace cb::sdk_impl {
namespace {

using files::Kernel;

namespace stdfs = std::filesystem;

// The description the emulator runs: `<stem>exact.sla` beside it when there is one (every flag as the chip keeps it), else its own.
stdfs::path cpu_description(const source::processors::Processor& p) {
    const stdfs::path folder = source::processors::languages();
    const stdfs::path own = folder / std::string(p.sla);
    stdfs::path exact = own;
    exact.replace_filename(cb::fs::to_text(own.stem()) + "exact.sla");
    std::error_code ec;
    return stdfs::is_regular_file(exact, ec) ? exact : own;
}

static_assert(CB_CPU_RAN == CB_MACHINE_RAN && CB_CPU_AT_STOP == CB_MACHINE_AT_STOP && CB_CPU_BAD_INSTRUCTION == CB_MACHINE_BAD_INSTRUCTION &&
              CB_CPU_ERROR == CB_MACHINE_FAILED);

// What a kernel call gave, as the SDK's status.
cb_status done(std::string_view call, CbStatus status) {
    if (CB_SUCCEEDED(status)) return CB_OK;
    if (status == CB_STATUS_NO_MEMORY) throw std::bad_alloc();
    return fail(CB_ERROR_INTERNAL, call, std::format("the kernel's machine gave 0x{:08X}", static_cast<std::uint32_t>(status)));
}

CbMachineInfo info_of(const cb_cpu& cpu) {
    CbMachineInfo info{};
    info.size = sizeof info;
    if (CB_FAILED(Kernel::get()->QueryMachine(cpu.machine, &info))) info = {};
    return info;
}

cb_status run_machine(std::string_view call, cb_cpu& cpu, CbMachineRun& run) {
    char reason[512] = "";
    run.size = sizeof run;
    if (const cb_status s = done(call, Kernel::get()->RunMachine(cpu.machine, &run, reason, sizeof reason)); s != CB_OK) return s;
    if (run.end != CB_MACHINE_FAILED) return CB_OK;
    return fail(CB_ERROR_UNSUPPORTED, call,
                std::format("{} at 0x{:x}: {}", cpu.processor->name, info_of(cpu).programCounter, *reason == '\0' ? "the instruction's p-code failed" : reason));
}

void CB_CALL tell_trace(void* context, std::uint64_t pc) {
    auto* const cpu = static_cast<cb_cpu*>(context);
    cpu->trace(cpu->trace_user, cpu, pc);
}

std::uint32_t CB_CALL tell_write(void* context, const char* space, std::uint64_t address, std::uint32_t size, std::uint64_t value) {
    const auto* const cpu = static_cast<const cb_cpu*>(context);
    cpu->watch(cpu->watch_user, space, address, size, value);
    return 0;   // (the write goes to memory too)
}

}  // namespace
}  // namespace cb::sdk_impl

using cb::files::Kernel;
using namespace cb::sdk_impl;

cb_cpu::~cb_cpu() {
    if (machine != CB_INVALID_HANDLE) Kernel::get()->CloseHandle(machine);
}

extern "C" {

cb_status cb_cpu_create(const char* arch, cb_cpu** out) {
    if (out != nullptr) *out = nullptr;
    return guarded("cb_cpu_create", [&]() -> cb_status {
        if (const cb_status s = require_init("cb_cpu_create"); s != CB_OK) return s;
        if (arch == nullptr || out == nullptr) return fail(CB_ERROR_INVALID_ARGUMENT, "cb_cpu_create", "the processor's name or the out pointer is NULL");
        const cb::source::processors::Processor* p = cb::source::processors::lookup(arch);
        if (p == nullptr)
            return fail(CB_ERROR_NOT_FOUND, "cb_cpu_create", std::format("no processor is named \"{}\" (cb_arch_list names them)", arch));
        if (p->sla.empty())
            return fail(CB_ERROR_UNSUPPORTED, "cb_cpu_create", std::format("{} has no SLEIGH description yet, so it cannot be emulated", p->name));
        const std::filesystem::path sla = cpu_description(*p);
        std::error_code ec;
        if (!std::filesystem::is_regular_file(sla, ec))
            return fail(CB_ERROR_NOT_FOUND, "cb_cpu_create",
                        std::format("{}'s description {} is not there (an installed SDK has it in share/codebreaker/languages)", p->name, cb::fs::to_text(sla)));
        if (Kernel::get() == nullptr)
            return fail(CB_ERROR_UNSUPPORTED, "cb_cpu_create", "the emulator is the kernel's (CodeBreaker.dll, Core.dll and Platform.dll), and it is not beside this library");
        std::vector<std::pair<std::string, int>> context;
        for (const auto& [name, value] : p->context) context.emplace_back(std::string(name), value);
        std::vector<CbMachineVariable> variables;
        for (const auto& [name, value] : context) variables.push_back({name.c_str(), value});
        const std::string description = cb::fs::to_text(sla);
        CbMachineRequest request{};
        request.size = sizeof request;
        request.objectFlags = CB_OBJECT_UNIQUE_NAME;
        const std::string name(p->name);
        request.name = name.c_str();
        request.description = description.c_str();
        request.variables = variables.data();
        request.variableCount = static_cast<std::uint32_t>(variables.size());
        auto cpu = std::make_unique<cb_cpu>();
        cpu->processor = p;
        char reason[512] = "";
        if (const CbStatus opened = Kernel::get()->OpenMachine(&request, &cpu->machine, reason, sizeof reason); CB_FAILED(opened))
            return *reason == '\0' ? done("cb_cpu_create", opened) : fail(CB_ERROR_INTERNAL, "cb_cpu_create", reason);
        CbRegisterInfo reg{};
        reg.size = sizeof reg;
        for (std::uint32_t i = 0; Kernel::get()->EnumerateRegisters(cpu->machine, i, &reg) == CB_STATUS_SUCCESS; ++i)
            cpu->registers.push_back(cb_register{reg.name, reg.byteCount});
        *out = cpu.release();
        return CB_OK;
    });
}

void cb_cpu_free(cb_cpu* cpu) { delete cpu; }

const char* cb_cpu_arch(const cb_cpu* cpu) { return cpu == nullptr ? "" : cpu->processor->name.data(); }

cb_status cb_cpu_load(cb_cpu* cpu, uint64_t address, const uint8_t* data, size_t size) {
    if (cpu == nullptr || (data == nullptr && size != 0)) return fail(CB_ERROR_INVALID_ARGUMENT, "cb_cpu_load", "the CPU or the data is NULL");
    return guarded("cb_cpu_load", [&]() -> cb_status {
        return done("cb_cpu_load", Kernel::get()->WriteMemory(cpu->machine, nullptr, address, data, size));
    });
}

cb_status cb_cpu_read(const cb_cpu* cpu, uint64_t address, uint8_t* out, size_t size) {
    if (cpu == nullptr || (out == nullptr && size != 0)) return fail(CB_ERROR_INVALID_ARGUMENT, "cb_cpu_read", "the CPU or the out buffer is NULL");
    return guarded("cb_cpu_read", [&]() -> cb_status {
        return done("cb_cpu_read", Kernel::get()->ReadMemory(cpu->machine, nullptr, address, out, size));
    });
}

const cb_register* cb_cpu_registers(const cb_cpu* cpu, size_t* count) {
    if (count != nullptr) *count = cpu == nullptr ? 0 : cpu->registers.size();
    return cpu == nullptr ? nullptr : cpu->registers.data();
}

cb_status cb_cpu_reg_get(const cb_cpu* cpu, const char* name, uint64_t* value) {
    if (cpu == nullptr || name == nullptr || value == nullptr) return fail(CB_ERROR_INVALID_ARGUMENT, "cb_cpu_reg_get", "the CPU, the name or the out value is NULL");
    return guarded("cb_cpu_reg_get", [&]() -> cb_status {
        const CbStatus status = Kernel::get()->ReadRegister(cpu->machine, name, value);
        if (status == CB_STATUS_NOT_FOUND)
            return fail(CB_ERROR_NOT_FOUND, "cb_cpu_reg_get", std::format("{} has no register \"{}\" (cb_cpu_registers lists them)", cpu->processor->name, name));
        return done("cb_cpu_reg_get", status);
    });
}

cb_status cb_cpu_reg_set(cb_cpu* cpu, const char* name, uint64_t value) {
    if (cpu == nullptr || name == nullptr) return fail(CB_ERROR_INVALID_ARGUMENT, "cb_cpu_reg_set", "the CPU or the name is NULL");
    return guarded("cb_cpu_reg_set", [&]() -> cb_status {
        const CbStatus status = Kernel::get()->WriteRegister(cpu->machine, name, value);
        if (status == CB_STATUS_NOT_FOUND)
            return fail(CB_ERROR_NOT_FOUND, "cb_cpu_reg_set", std::format("{} has no register \"{}\" (cb_cpu_registers lists them)", cpu->processor->name, name));
        return done("cb_cpu_reg_set", status);
    });
}

uint64_t cb_cpu_pc(const cb_cpu* cpu) { return cpu == nullptr ? 0 : info_of(*cpu).programCounter; }

cb_status cb_cpu_set_pc(cb_cpu* cpu, uint64_t pc) {
    if (cpu == nullptr) return fail(CB_ERROR_INVALID_ARGUMENT, "cb_cpu_set_pc", "the CPU is NULL");
    return guarded("cb_cpu_set_pc", [&]() -> cb_status {
        return done("cb_cpu_set_pc", Kernel::get()->SetProgramCounter(cpu->machine, pc));
    });
}

cb_status cb_cpu_step(cb_cpu* cpu, cb_cpu_stop* stop) {
    if (cpu == nullptr) return fail(CB_ERROR_INVALID_ARGUMENT, "cb_cpu_step", "the CPU is NULL");
    return guarded("cb_cpu_step", [&]() -> cb_status {
        CbMachineRun run{};
        run.maximumSteps = 1;
        run.end = CB_MACHINE_FAILED;
        const cb_status status = run_machine("cb_cpu_step", *cpu, run);
        if (stop != nullptr) *stop = static_cast<cb_cpu_stop>(run.end);
        return status;
    });
}

cb_status cb_cpu_run(cb_cpu* cpu, uint64_t max_steps, const uint64_t* until, cb_cpu_run_result* out) {
    if (cpu == nullptr) return fail(CB_ERROR_INVALID_ARGUMENT, "cb_cpu_run", "the CPU is NULL");
    return guarded("cb_cpu_run", [&]() -> cb_status {
        CbMachineRun run{};
        run.stops = until;
        run.stopCount = until != nullptr ? 1 : 0;
        run.maximumSteps = max_steps;
        run.end = CB_MACHINE_FAILED;
        const cb_status status = run_machine("cb_cpu_run", *cpu, run);
        if (out != nullptr) *out = cb_cpu_run_result{run.stepCount, run.end};
        return status;
    });
}

uint64_t cb_cpu_steps(const cb_cpu* cpu) { return cpu == nullptr ? 0 : info_of(*cpu).stepCount; }

cb_status cb_cpu_trace(cb_cpu* cpu, cb_cpu_trace_fn trace, void* user) {
    if (cpu == nullptr) return fail(CB_ERROR_INVALID_ARGUMENT, "cb_cpu_trace", "the CPU is NULL");
    return guarded("cb_cpu_trace", [&]() -> cb_status {
        cpu->trace = trace;
        cpu->trace_user = user;
        return done("cb_cpu_trace", Kernel::get()->SetTraceRoutine(cpu->machine, trace == nullptr ? nullptr : tell_trace, cpu));
    });
}

cb_status cb_cpu_watch_writes(cb_cpu* cpu, cb_cpu_write_fn watch, void* user) {
    if (cpu == nullptr) return fail(CB_ERROR_INVALID_ARGUMENT, "cb_cpu_watch_writes", "the CPU is NULL");
    return guarded("cb_cpu_watch_writes", [&]() -> cb_status {
        cpu->watch = watch;
        cpu->watch_user = user;
        return done("cb_cpu_watch_writes", Kernel::get()->SetMemoryRoutines(cpu->machine, nullptr, watch == nullptr ? nullptr : tell_write, cpu));
    });
}

}  // extern "C"
