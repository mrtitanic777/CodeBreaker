// cb-unity: alone (file-local names that other files in a batch also use)
// emulate/cpu/own_unicorn.cpp -- Unicorn's functions answered by CodeBreaker's own x86 machines (own_x86.hpp).
#include <cstdarg>
#include <functional>
#include <map>
#include <vector>

#include "core/unicorn_api.hpp"
#include "emulate/cpu/own_x86.hpp"
#include "emulate/cpu/pcode_cpu_x86.hpp"
#include "emulate/unicorn_uc.hpp"

#ifdef _MSC_VER
#pragma warning(push, 0)
#endif
#include <unicorn/x86.h>
#ifdef _MSC_VER
#pragma warning(pop)
#endif

struct uc_context {
    std::unique_ptr<cb::emulate::own_x86::Engine::Saved> saved;
};

namespace cb::emulate::own_x86 {

namespace {

// The 64-bit machine: the engine of the x86-64 lanes, with none of Unicorn's to hand anything to.
class Machine64 final : public Engine {
public:
    Machine64() : uc_(pcode_cpu::open_x86_alone(64)) {}

    uc_err map(std::uint64_t address, std::uint64_t size, void* host) override {
        if (host != nullptr) return UC_ERR_ARG;
        return guarded([&] { uc_->mem_map(address, size); });
    }
    uc_err unmap(std::uint64_t address, std::uint64_t size) override {
        return guarded([&] { uc_->mem_unmap(address, size); });
    }
    uc_err read(std::uint64_t address, void* out, std::size_t size) override {
        return guarded([&] {
            const Bytes b = uc_->mem_read(address, size);
            std::copy(b.begin(), b.end(), static_cast<std::uint8_t*>(out));
        });
    }
    uc_err write(std::uint64_t address, const void* data, std::size_t size) override {
        return guarded([&] { uc_->mem_write(address, ByteView(static_cast<const std::uint8_t*>(data), size)); });
    }
    uc_err reg_read(int id, void* out) override {
        return guarded([&] {
            if (id >= UC_X86_REG_XMM0 && id <= UC_X86_REG_XMM15) {
                const Bytes b = pcode_cpu::read_xmm(*uc_, static_cast<unsigned>(id - UC_X86_REG_XMM0));
                std::copy(b.begin(), b.end(), static_cast<std::uint8_t*>(out));
                return;
            }
            const std::uint64_t v = uc_->reg_read(id);
            std::memcpy(out, &v, width(id));
        });
    }
    uc_err reg_write(int id, const void* value) override {
        return guarded([&] {
            if (id >= UC_X86_REG_XMM0 && id <= UC_X86_REG_XMM15) return pcode_cpu::write_xmm(*uc_, static_cast<unsigned>(id - UC_X86_REG_XMM0), ByteView(static_cast<const std::uint8_t*>(value), 16));
            std::uint64_t v = 0;
            std::memcpy(&v, value, width(id));
            uc_->reg_write(id, v);
        });
    }
    uc_err start(std::uint64_t begin, std::uint64_t until, std::uint64_t timeout_us, std::size_t count) override {
        return guarded([&] { uc_->emu_start(begin, until, timeout_us, count); });
    }
    void stop() override { uc_->emu_stop(); }
    uc_err hook_add(uc_hook* handle, int types, void* callback, void* user, std::uint64_t begin, std::uint64_t end, int insn) override {
        const auto on = std::make_shared<bool>(true);
        uc_engine* self = reinterpret_cast<uc_engine*>(static_cast<Engine*>(this));
        if (types == UC_HOOK_CODE) {
            if (begin > end) begin = 0, end = ~std::uint64_t{0};
            uc_->hook_add_code([=](core16::Uc&, std::uint64_t at, std::uint32_t size) { if (*on) reinterpret_cast<uc_cb_hookcode_t>(callback)(self, at, size, user); }, begin, end);
        } else if (types == UC_HOOK_INSN && insn == UC_X86_INS_SYSCALL) {
            syscall_ = pcode_cpu::hook_syscall(*uc_, [=](core16::Uc&) { if (*on) reinterpret_cast<uc_cb_insn_syscall_t>(callback)(self, user); });
        } else if (types == UC_HOOK_INSN && insn == UC_X86_INS_IN) {
            uc_->hook_add_insn_in([=](core16::Uc&, std::uint32_t port, std::uint32_t size) { return *on ? reinterpret_cast<uc_cb_insn_in_t>(callback)(self, port, static_cast<int>(size), user) : 0u; });
        } else if (types == UC_HOOK_INSN && insn == UC_X86_INS_OUT) {
            uc_->hook_add_insn_out([=](core16::Uc&, std::uint32_t port, std::uint32_t size, std::uint32_t v) { if (*on) reinterpret_cast<uc_cb_insn_out_t>(callback)(self, port, static_cast<int>(size), v, user); });
        } else {
            return UC_ERR_HOOK;   // (no lane of 64-bit code hooks memory, blocks or interrupts)
        }
        *handle = ++last_;
        hooks_[*handle] = on;
        return UC_ERR_OK;
    }
    uc_err hook_del(uc_hook handle) override {
        const auto it = hooks_.find(handle);
        if (it == hooks_.end()) return UC_ERR_ARG;
        *it->second = false;
        hooks_.erase(it);
        return UC_ERR_OK;
    }
    struct State final : Saved {
        std::unique_ptr<core16::Uc::Context> context;
    };
    std::unique_ptr<Saved> save() override {
        auto s = std::make_unique<State>();
        s->context = uc_->context_save();
        return s;
    }
    void restore(const Saved& saved) override { uc_->context_restore(*static_cast<const State&>(saved).context); }
    void forget_code() override { uc_->ctl_flush_tb(); }

private:
    // How many bytes Unicorn gives for a register (the table's callers may have room for no more).
    static std::size_t width(int id) {
        static const std::map<int, std::size_t> widths = [] {
            std::map<int, std::size_t> w;
            for (const auto& [name, number] : unicorn_uc::x86_registers()) {
                std::size_t n = 8;
                if (name == "EIP" || name == "EFLAGS" || name == "MXCSR" || (name.size() == 3 && name[0] == 'E') || (name.size() >= 3 && name[0] == 'R' && name.back() == 'D')) n = 4;
                else if (name == "IP" || (name.size() == 2 && (name[1] == 'X' || name[1] == 'I' || name[1] == 'P' || name[1] == 'S') && name[0] != 'R') || (name.size() >= 3 && name[0] == 'R' && name.back() == 'W')) n = 2;
                else if ((name.size() == 2 && (name[1] == 'L' || name[1] == 'H')) || name == "SIL" || name == "DIL" || name == "BPL" || name == "SPL" || (name.size() >= 3 && name[0] == 'R' && name.back() == 'B')) n = 1;
                w[number] = n;
            }
            return w;
        }();
        const auto it = widths.find(id);
        return it == widths.end() ? 8 : it->second;
    }
    static uc_err guarded(const auto& work) {
        try {
            work();
            return UC_ERR_OK;
        } catch (const unicorn_uc::UcFault& fault) {
            return static_cast<uc_err>(fault.code());
        } catch (const Error&) {
            return UC_ERR_ARG;
        }
    }

    std::unique_ptr<core16::Uc> uc_;
    std::shared_ptr<void> syscall_;
    std::map<uc_hook, std::shared_ptr<bool>> hooks_;
    uc_hook last_ = 0;
};

Engine& engine(uc_engine* uc) { return *reinterpret_cast<Engine*>(uc); }

uc_err own_open(uc_arch arch, uc_mode mode, uc_engine** out) {
    if (arch != UC_ARCH_X86) return UC_ERR_ARCH;
    if (mode != UC_MODE_16 && mode != UC_MODE_32 && mode != UC_MODE_64) return UC_ERR_MODE;
    std::unique_ptr<Engine> made = mode == UC_MODE_64 ? open_machine_64() : open_machine(mode == UC_MODE_16 ? 16 : 32);
    *out = reinterpret_cast<uc_engine*>(made.release());
    return UC_ERR_OK;
}
uc_err own_close(uc_engine* uc) {
    delete &engine(uc);
    return UC_ERR_OK;
}
uc_err own_hook_add(uc_engine* uc, uc_hook* handle, int type, void* callback, void* user, std::uint64_t begin, std::uint64_t end, ...) {
    int insn = 0;
    if (type == UC_HOOK_INSN) {
        va_list more;
        va_start(more, end);
        insn = va_arg(more, int);
        va_end(more);
    }
    return engine(uc).hook_add(handle, type, callback, user, begin, end, insn);
}
uc_err own_ctl(uc_engine* uc, uc_control_type control, ...) {
    const auto asked = static_cast<unsigned>(control);
    if ((asked >> 30) != UC_CTL_IO_WRITE) return UC_ERR_ARG;
    const unsigned what = asked & 0x3FFFFFF;
    if (what == UC_CTL_TB_FLUSH || what == UC_CTL_TB_REMOVE_CACHE) engine(uc).forget_code();
    return UC_ERR_OK;   // (the rest sizes or picks parts of Unicorn's that are not here)
}
const char* own_strerror(uc_err code) {
    switch (code) {   // (Unicorn's texts: recorded results carry them)
        case UC_ERR_OK: return "OK (UC_ERR_OK)";
        case UC_ERR_NOMEM: return "No memory available or memory not present (UC_ERR_NOMEM)";
        case UC_ERR_ARCH: return "Invalid/unsupported architecture (UC_ERR_ARCH)";
        case UC_ERR_HANDLE: return "Invalid handle (UC_ERR_HANDLE)";
        case UC_ERR_MODE: return "Invalid mode (UC_ERR_MODE)";
        case UC_ERR_VERSION: return "Different API version between core & binding (UC_ERR_VERSION)";
        case UC_ERR_READ_UNMAPPED: return "Invalid memory read (UC_ERR_READ_UNMAPPED)";
        case UC_ERR_WRITE_UNMAPPED: return "Invalid memory write (UC_ERR_WRITE_UNMAPPED)";
        case UC_ERR_FETCH_UNMAPPED: return "Invalid memory fetch (UC_ERR_FETCH_UNMAPPED)";
        case UC_ERR_HOOK: return "Invalid hook type (UC_ERR_HOOK)";
        case UC_ERR_INSN_INVALID: return "Invalid instruction (UC_ERR_INSN_INVALID)";
        case UC_ERR_MAP: return "Invalid memory mapping (UC_ERR_MAP)";
        case UC_ERR_WRITE_PROT: return "Write to write-protected memory (UC_ERR_WRITE_PROT)";
        case UC_ERR_READ_PROT: return "Read from non-readable memory (UC_ERR_READ_PROT)";
        case UC_ERR_FETCH_PROT: return "Fetch from non-executable memory (UC_ERR_FETCH_PROT)";
        case UC_ERR_ARG: return "Invalid argument (UC_ERR_ARG)";
        case UC_ERR_READ_UNALIGNED: return "Read from unaligned memory (UC_ERR_READ_UNALIGNED)";
        case UC_ERR_WRITE_UNALIGNED: return "Write to unaligned memory (UC_ERR_WRITE_UNALIGNED)";
        case UC_ERR_FETCH_UNALIGNED: return "Fetch from unaligned memory (UC_ERR_FETCH_UNALIGNED)";
        case UC_ERR_HOOK_EXIST: return "Hook for this type event already exists (UC_ERR_HOOK_EXIST)";
        case UC_ERR_RESOURCE: return "Insufficient resource (UC_ERR_RESOURCE)";
        case UC_ERR_EXCEPTION: return "Unhandled CPU exception (UC_ERR_EXCEPTION)";
        default: return "Unknown error code";
    }
}

}  // namespace

const emu::unicorn::Api& table() {
    static const emu::unicorn::Api functions = [] {
        emu::unicorn::Api t;
        t.uc_version = [](unsigned* major, unsigned* minor) { return *major = UC_API_MAJOR, *minor = UC_API_MINOR, static_cast<unsigned>((UC_API_MAJOR << 24) + (UC_API_MINOR << 16)); };
        t.uc_arch_supported = [](uc_arch arch) { return arch == UC_ARCH_X86; };
        t.uc_open = &own_open;
        t.uc_close = &own_close;
        t.uc_query = [](uc_engine*, uc_query_type, std::size_t*) { return UC_ERR_ARG; };
        t.uc_errno = [](uc_engine*) { return UC_ERR_OK; };
        t.uc_strerror = &own_strerror;
        t.uc_reg_write = [](uc_engine* uc, int id, const void* value) { return engine(uc).reg_write(id, value); };
        t.uc_reg_read = [](uc_engine* uc, int id, void* value) { return engine(uc).reg_read(id, value); };
        t.uc_reg_write_batch = [](uc_engine* uc, const int* ids, void* const* values, int count) {
            for (int i = 0; i < count; ++i)
                if (const uc_err e = engine(uc).reg_write(ids[i], values[i]); e != UC_ERR_OK) return e;
            return UC_ERR_OK;
        };
        t.uc_reg_read_batch = [](uc_engine* uc, const int* ids, void** values, int count) {
            for (int i = 0; i < count; ++i)
                if (const uc_err e = engine(uc).reg_read(ids[i], values[i]); e != UC_ERR_OK) return e;
            return UC_ERR_OK;
        };
        t.uc_mem_write = [](uc_engine* uc, std::uint64_t address, const void* data, std::uint64_t size) { return engine(uc).write(address, data, static_cast<std::size_t>(size)); };
        t.uc_mem_read = [](uc_engine* uc, std::uint64_t address, void* data, std::uint64_t size) { return engine(uc).read(address, data, static_cast<std::size_t>(size)); };
        t.uc_mem_map = [](uc_engine* uc, std::uint64_t address, std::uint64_t size, std::uint32_t) { return engine(uc).map(address, size, nullptr); };
        t.uc_mem_map_ptr = [](uc_engine* uc, std::uint64_t address, std::uint64_t size, std::uint32_t, void* host) { return host == nullptr ? UC_ERR_ARG : engine(uc).map(address, size, host); };
        t.uc_mem_unmap = [](uc_engine* uc, std::uint64_t address, std::uint64_t size) { return engine(uc).unmap(address, size); };
        t.uc_mem_protect = [](uc_engine*, std::uint64_t, std::uint64_t, std::uint32_t) { return UC_ERR_OK; };
        t.uc_mem_regions = [](uc_engine*, uc_mem_region**, std::uint32_t*) { return UC_ERR_ARG; };
        t.uc_free = [](void*) { return UC_ERR_ARG; };
        t.uc_emu_start = [](uc_engine* uc, std::uint64_t begin, std::uint64_t until, std::uint64_t timeout, std::size_t count) { return engine(uc).start(begin, until, timeout, count); };
        t.uc_emu_stop = [](uc_engine* uc) { return engine(uc).stop(), UC_ERR_OK; };
        t.uc_hook_add = &own_hook_add;
        t.uc_hook_del = [](uc_engine* uc, uc_hook handle) { return engine(uc).hook_del(handle); };
        t.uc_context_alloc = [](uc_engine*, uc_context** out) { return *out = new uc_context, UC_ERR_OK; };
        t.uc_context_save = [](uc_engine* uc, uc_context* context) { return context->saved = engine(uc).save(), UC_ERR_OK; };
        t.uc_context_restore = [](uc_engine* uc, uc_context* context) { return context->saved ? (engine(uc).restore(*context->saved), UC_ERR_OK) : UC_ERR_ARG; };
        t.uc_context_free = [](uc_context* context) { return delete context, UC_ERR_OK; };
        t.uc_context_size = [](uc_engine*) { return sizeof(uc_context); };
        t.uc_context_reg_read = [](uc_context*, int, void*) { return UC_ERR_ARG; };
        t.uc_context_reg_write = [](uc_context*, int, const void*) { return UC_ERR_ARG; };
        t.uc_ctl = &own_ctl;
        return t;
    }();
    return functions;
}

std::unique_ptr<Engine> open_machine_64() { return std::make_unique<Machine64>(); }

void offer() { emu::unicorn::offer_own(&table); }

}  // namespace cb::emulate::own_x86
