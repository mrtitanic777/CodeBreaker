// sdk/emulate.cpp -- emulate.h over the one emulator (decompile/engine/pcode_emulator: sleigh::Emulator), on the processors' descriptions
// (source/processors), the exact build of a description where there is one.
#include <cstddef>
#include <format>
#include <memory>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "cb/emulate.h"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "decompile/engine/pcode_emulator.hh"
#include "sdk/runtime.hpp"
#include "source/processors.hpp"

namespace sl = cb::decompile::sleigh;

struct cb_cpu {
    const cb::source::processors::Processor* processor = nullptr;
    std::unique_ptr<sl::Emulator> emulator;
    std::vector<cb_register> registers;   // point into the emulator's own list
    cb_cpu_trace_fn trace = nullptr;
    void* trace_user = nullptr;
    cb_cpu_write_fn watch = nullptr;
    void* watch_user = nullptr;
    std::string space;                    // (the space a watched write went to, NUL-terminated for the callback)
};

namespace cb::sdk_impl {
namespace {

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

cb_cpu_stop stop_of(sl::Emulator::Status s) {
    switch (s) {
        case sl::Emulator::Status::Ok: return CB_CPU_RAN;
        case sl::Emulator::Status::Stopped: return CB_CPU_AT_STOP;
        case sl::Emulator::Status::BadInstruction: return CB_CPU_BAD_INSTRUCTION;
        case sl::Emulator::Status::Error: return CB_CPU_ERROR;
    }
    return CB_CPU_ERROR;
}

cb_status cpu_failed(std::string_view call, const cb_cpu& cpu) {
    return fail(CB_ERROR_UNSUPPORTED, call,
                std::format("{} at 0x{:x}: {}", cpu.processor->name, cpu.emulator->pc(),
                            cpu.emulator->lastError().empty() ? "the instruction's p-code failed" : cpu.emulator->lastError()));
}

}  // namespace
}  // namespace cb::sdk_impl

using namespace cb::sdk_impl;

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
        std::vector<std::pair<std::string, int>> context;
        for (const auto& [name, value] : p->context) context.emplace_back(std::string(name), value);
        auto cpu = std::make_unique<cb_cpu>();
        cpu->processor = p;
        cpu->emulator = std::make_unique<sl::Emulator>(sla, context);
        for (const sl::Emulator::Register& r : cpu->emulator->registers()) cpu->registers.push_back(cb_register{r.name.c_str(), r.size});
        *out = cpu.release();
        return CB_OK;
    });
}

void cb_cpu_free(cb_cpu* cpu) { delete cpu; }

const char* cb_cpu_arch(const cb_cpu* cpu) { return cpu == nullptr ? "" : cpu->processor->name.data(); }

cb_status cb_cpu_load(cb_cpu* cpu, uint64_t address, const uint8_t* data, size_t size) {
    if (cpu == nullptr || (data == nullptr && size != 0)) return fail(CB_ERROR_INVALID_ARGUMENT, "cb_cpu_load", "the CPU or the data is NULL");
    return guarded("cb_cpu_load", [&]() -> cb_status {
        if (size != 0) cpu->emulator->load(address, data, size);
        return CB_OK;
    });
}

cb_status cb_cpu_read(const cb_cpu* cpu, uint64_t address, uint8_t* out, size_t size) {
    if (cpu == nullptr || (out == nullptr && size != 0)) return fail(CB_ERROR_INVALID_ARGUMENT, "cb_cpu_read", "the CPU or the out buffer is NULL");
    return guarded("cb_cpu_read", [&]() -> cb_status {
        if (size != 0) cpu->emulator->read(address, out, size);
        return CB_OK;
    });
}

const cb_register* cb_cpu_registers(const cb_cpu* cpu, size_t* count) {
    if (count != nullptr) *count = cpu == nullptr ? 0 : cpu->registers.size();
    return cpu == nullptr ? nullptr : cpu->registers.data();
}

cb_status cb_cpu_reg_get(const cb_cpu* cpu, const char* name, uint64_t* value) {
    if (cpu == nullptr || name == nullptr || value == nullptr) return fail(CB_ERROR_INVALID_ARGUMENT, "cb_cpu_reg_get", "the CPU, the name or the out value is NULL");
    return guarded("cb_cpu_reg_get", [&]() -> cb_status {
        const std::string n(name);
        if (!cpu->emulator->hasReg(n))
            return fail(CB_ERROR_NOT_FOUND, "cb_cpu_reg_get", std::format("{} has no register \"{}\" (cb_cpu_registers lists them)", cpu->processor->name, n));
        *value = cpu->emulator->reg(n);
        return CB_OK;
    });
}

cb_status cb_cpu_reg_set(cb_cpu* cpu, const char* name, uint64_t value) {
    if (cpu == nullptr || name == nullptr) return fail(CB_ERROR_INVALID_ARGUMENT, "cb_cpu_reg_set", "the CPU or the name is NULL");
    return guarded("cb_cpu_reg_set", [&]() -> cb_status {
        const std::string n(name);
        if (!cpu->emulator->hasReg(n))
            return fail(CB_ERROR_NOT_FOUND, "cb_cpu_reg_set", std::format("{} has no register \"{}\" (cb_cpu_registers lists them)", cpu->processor->name, n));
        cpu->emulator->setReg(n, value);
        return CB_OK;
    });
}

uint64_t cb_cpu_pc(const cb_cpu* cpu) { return cpu == nullptr ? 0 : cpu->emulator->pc(); }

cb_status cb_cpu_set_pc(cb_cpu* cpu, uint64_t pc) {
    if (cpu == nullptr) return fail(CB_ERROR_INVALID_ARGUMENT, "cb_cpu_set_pc", "the CPU is NULL");
    return guarded("cb_cpu_set_pc", [&]() -> cb_status {
        cpu->emulator->setPc(pc);
        return CB_OK;
    });
}

cb_status cb_cpu_step(cb_cpu* cpu, cb_cpu_stop* stop) {
    if (cpu == nullptr) return fail(CB_ERROR_INVALID_ARGUMENT, "cb_cpu_step", "the CPU is NULL");
    return guarded("cb_cpu_step", [&]() -> cb_status {
        const sl::Emulator::Status s = cpu->emulator->step();
        if (stop != nullptr) *stop = stop_of(s);
        return s == sl::Emulator::Status::Error ? cpu_failed("cb_cpu_step", *cpu) : CB_OK;
    });
}

cb_status cb_cpu_run(cb_cpu* cpu, uint64_t max_steps, const uint64_t* until, cb_cpu_run_result* out) {
    if (cpu == nullptr) return fail(CB_ERROR_INVALID_ARGUMENT, "cb_cpu_run", "the CPU is NULL");
    return guarded("cb_cpu_run", [&]() -> cb_status {
        sl::Emulator& e = *cpu->emulator;
        if (until != nullptr) e.addStop(*until);
        sl::Emulator::RunResult r;
        try {
            r = e.run(max_steps);
        } catch (...) {
            if (until != nullptr) e.clearStops();
            throw;
        }
        if (until != nullptr) e.clearStops();
        if (out != nullptr) *out = cb_cpu_run_result{r.steps, static_cast<uint32_t>(stop_of(r.status))};
        return r.status == sl::Emulator::Status::Error ? cpu_failed("cb_cpu_run", *cpu) : CB_OK;
    });
}

uint64_t cb_cpu_steps(const cb_cpu* cpu) { return cpu == nullptr ? 0 : cpu->emulator->steps(); }

cb_status cb_cpu_trace(cb_cpu* cpu, cb_cpu_trace_fn trace, void* user) {
    if (cpu == nullptr) return fail(CB_ERROR_INVALID_ARGUMENT, "cb_cpu_trace", "the CPU is NULL");
    return guarded("cb_cpu_trace", [&]() -> cb_status {
        cpu->trace = trace;
        cpu->trace_user = user;
        if (trace == nullptr) cpu->emulator->onTrace({});
        else cpu->emulator->onTrace([cpu](std::uint64_t pc, const sl::Emulator&) { cpu->trace(cpu->trace_user, cpu, pc); });
        return CB_OK;
    });
}

cb_status cb_cpu_watch_writes(cb_cpu* cpu, cb_cpu_write_fn watch, void* user) {
    if (cpu == nullptr) return fail(CB_ERROR_INVALID_ARGUMENT, "cb_cpu_watch_writes", "the CPU is NULL");
    return guarded("cb_cpu_watch_writes", [&]() -> cb_status {
        cpu->watch = watch;
        cpu->watch_user = user;
        if (watch == nullptr) cpu->emulator->onWrite({});
        else
            cpu->emulator->onWrite([cpu](std::string_view space, std::uint64_t address, unsigned size, std::uint64_t value) {
                cpu->space.assign(space);
                cpu->watch(cpu->watch_user, cpu->space.c_str(), address, size, value);
                return false;   // (the write goes to memory too)
            });
        return CB_OK;
    });
}

}  // extern "C"
