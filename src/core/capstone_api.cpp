#include "core/capstone_api.hpp"

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <format>
#include <map>
#include <memory>
#include <mutex>
#include <unordered_set>
#include <utility>

#include "core/env.hpp"

namespace cb::disasm::capstone {

namespace {

// ---- capstone.dll: the architectures CodeBreaker's own disassembler does not answer for yet (PowerPC, ARM, AArch64) ---------------

struct Loaded {
    DynLib lib;
    Api api;
    Loaded() : lib(DynLib::load_beside_exe("capstone.dll")) {
#define CB_X(name) api.name = lib.function<decltype(&::name)>(#name);
        CB_CAPSTONE_FUNCTIONS(CB_X)
#undef CB_X
        // The structures in capstone.h are those of one major version: a library of another lays its records out differently
        // (a system's libcapstone 4 under this program's 5 headers), and reading them would be reading the wrong bytes.
        int major = 0, minor = 0;
        api.cs_version(&major, &minor);
        if (major != CS_API_MAJOR)
            throw NotFoundError(lib.path(), 0, std::format("this program needs Capstone {}.x, the library found is {}.{}", CS_API_MAJOR, major, minor));
    }
};

const Loaded& loaded() {
    // (never destroyed: thread-local objects of other threads and of main may close their handles through it after
    // the static destructors have run, on the standard libraries that order them so)
    static const Loaded& instance = *new Loaded;
    return instance;
}

// ---- x86: CodeBreaker's own disassembler, through the provider installed from above ----------------------------------------------

// (installed once at start; read on every instruction, so without a lock)
std::atomic<const X86Provider*> g_provider{nullptr};

const X86Provider& provider() {
    static const X86Provider none;
    const X86Provider* p = g_provider.load(std::memory_order_acquire);
    return p != nullptr ? *p : none;
}

constexpr std::uint32_t kMagic = 0xCB0C5A11;

struct Handle {
    std::uint32_t magic = kMagic;
    cs_arch arch = CS_ARCH_X86;
    unsigned bits = 32;
    bool own = true;          // x86 on CodeBreaker's disassembler; else `inner` is capstone.dll's handle
    bool detail = false;
    csh inner = 0;
    cs_err error = CS_ERR_OK;
};

Handle* handle_of(csh h) {
    auto* p = reinterpret_cast<Handle*>(h);
    return p != nullptr && p->magic == kMagic ? p : nullptr;
}

// The instructions this file allocated (cs_free gives capstone.dll's own back to it).
std::mutex g_lock;
std::unordered_set<const cs_insn*>& ours() {
    static auto& set = *new std::unordered_set<const cs_insn*>;
    return set;
}

// ---- the API -----------------------------------------------------------------------------------------------------------------------

unsigned int CAPSTONE_API my_version(int* major, int* minor) {
    if (major) *major = CS_API_MAJOR;
    if (minor) *minor = CS_API_MINOR;
    return (CS_API_MAJOR << 8) + CS_API_MINOR;
}

bool CAPSTONE_API my_support(int query) {
    if (query == CS_ARCH_X86) return true;
    try { return loaded().api.cs_support(query); } catch (...) { return false; }
}

cs_err CAPSTONE_API my_open(cs_arch arch, cs_mode mode, csh* handle) {
    auto h = std::make_unique<Handle>();
    h->arch = arch;
    const X86Provider& x86 = provider();
    if (arch == CS_ARCH_X86 && x86.decode != nullptr && !cb::env::flag("CB_X86_CAPSTONE")) {
        if (mode == CS_MODE_16) h->bits = 16;
        else if (mode == CS_MODE_32) h->bits = 32;
        else if (mode == CS_MODE_64) h->bits = 64;
        else return CS_ERR_MODE;
        if (!x86.ready(h->bits)) return CS_ERR_MEMSETUP;   // (no description to read)
    } else {
        h->own = false;
        const cs_err e = loaded().api.cs_open(arch, mode, &h->inner);
        if (e != CS_ERR_OK) return e;
    }
    *handle = reinterpret_cast<csh>(h.release());
    return CS_ERR_OK;
}

cs_err CAPSTONE_API my_close(csh* handle) {
    Handle* h = handle ? handle_of(*handle) : nullptr;
    if (h == nullptr) return CS_ERR_CSH;
    if (!h->own) loaded().api.cs_close(&h->inner);
    h->magic = 0;
    delete h;
    *handle = 0;
    return CS_ERR_OK;
}

cs_err CAPSTONE_API my_option(csh handle, cs_opt_type type, size_t value) {
    Handle* h = handle_of(handle);
    if (h == nullptr) return CS_ERR_CSH;
    if (!h->own) return loaded().api.cs_option(h->inner, type, value);
    if (type == CS_OPT_DETAIL) {
        h->detail = value == CS_OPT_ON;
        return CS_ERR_OK;
    }
    if (type == CS_OPT_SYNTAX && (value == CS_OPT_SYNTAX_DEFAULT || value == CS_OPT_SYNTAX_INTEL)) return CS_ERR_OK;
    return CS_ERR_OPTION;
}

cs_err CAPSTONE_API my_errno(csh handle) {
    Handle* h = handle_of(handle);
    if (h == nullptr) return CS_ERR_CSH;
    return h->own ? h->error : loaded().api.cs_errno(h->inner);
}

const char* CAPSTONE_API my_strerror(cs_err code) {
    switch (code) {
        case CS_ERR_OK: return "OK (CS_ERR_OK)";
        case CS_ERR_MEM: return "Out of memory (CS_ERR_MEM)";
        case CS_ERR_ARCH: return "Invalid/unsupported architecture(CS_ERR_ARCH)";
        case CS_ERR_HANDLE: return "Invalid handle (CS_ERR_HANDLE)";
        case CS_ERR_CSH: return "Invalid csh (CS_ERR_CSH)";
        case CS_ERR_MODE: return "Invalid mode (CS_ERR_MODE)";
        case CS_ERR_OPTION: return "Invalid option (CS_ERR_OPTION)";
        case CS_ERR_DETAIL: return "Details are unavailable (CS_ERR_DETAIL)";
        case CS_ERR_MEMSETUP: return "The processor description could not be read (CS_ERR_MEMSETUP)";
        default: return "Unknown error code";
    }
}

cs_insn* allocate(std::size_t count, bool detail) {
    auto* insns = static_cast<cs_insn*>(std::calloc(count, sizeof(cs_insn)));
    if (insns == nullptr) return nullptr;
    if (detail)
        for (std::size_t i = 0; i < count; ++i) insns[i].detail = static_cast<cs_detail*>(std::calloc(1, sizeof(cs_detail)));
    std::lock_guard<std::mutex> lock(g_lock);
    ours().insert(insns);
    return insns;
}

void CAPSTONE_API my_free(cs_insn* insn, size_t count) {
    if (insn == nullptr) return;
    {
        std::lock_guard<std::mutex> lock(g_lock);
        if (ours().erase(insn) == 0) {
            loaded().api.cs_free(insn, count);
            return;
        }
    }
    for (std::size_t i = 0; i < count; ++i) std::free(insn[i].detail);
    std::free(insn);
}

size_t CAPSTONE_API my_disasm(csh handle, const uint8_t* code, size_t code_size, uint64_t address, size_t count, cs_insn** insn) {
    Handle* h = handle_of(handle);
    if (h == nullptr) return 0;
    if (!h->own) return loaded().api.cs_disasm(h->inner, code, code_size, address, count, insn);
    std::vector<cs_insn> got;
    std::vector<cs_detail> details;
    std::size_t offset = 0;
    while (offset < code_size && (count == 0 || got.size() < count)) {
        cs_insn one{};
        cs_detail detail{};
        one.detail = h->detail ? &detail : nullptr;
        if (!provider().decode(h->bits, h->detail, code + offset, code_size - offset, address + offset, &one)) break;
        offset += one.size;
        got.push_back(one);
        if (h->detail) details.push_back(detail);
    }
    *insn = nullptr;
    if (got.empty()) return 0;
    cs_insn* out = allocate(got.size(), h->detail);
    if (out == nullptr) {
        h->error = CS_ERR_MEM;
        return 0;
    }
    for (std::size_t i = 0; i < got.size(); ++i) {
        cs_detail* keep = out[i].detail;
        out[i] = got[i];
        out[i].detail = keep;
        if (keep != nullptr) *keep = details[i];
    }
    *insn = out;
    return got.size();
}

cs_insn* CAPSTONE_API my_malloc(csh handle) {
    Handle* h = handle_of(handle);
    if (h == nullptr) return nullptr;
    if (!h->own) return loaded().api.cs_malloc(h->inner);
    return allocate(1, true);
}

bool CAPSTONE_API my_disasm_iter(csh handle, const uint8_t** code, size_t* size, uint64_t* address, cs_insn* insn) {
    Handle* h = handle_of(handle);
    if (h == nullptr) return false;
    if (!h->own) return loaded().api.cs_disasm_iter(h->inner, code, size, address, insn);
    if (*size == 0) return false;
    cs_detail* detail = insn->detail;
    if (!h->detail) insn->detail = nullptr;
    const bool ok = provider().decode(h->bits, h->detail, *code, *size, *address, insn);
    insn->detail = detail;
    if (!ok) return false;
    *code += insn->size;
    *size -= insn->size;
    *address += insn->size;
    return true;
}

const char* CAPSTONE_API my_reg_name(csh handle, unsigned int reg_id) {
    Handle* h = handle_of(handle);
    if (h == nullptr) return nullptr;
    if (!h->own) return loaded().api.cs_reg_name(h->inner, reg_id);
    return provider().register_name(h->bits, reg_id);
}

const char* CAPSTONE_API my_insn_name(csh handle, unsigned int insn_id) {
    Handle* h = handle_of(handle);
    if (h == nullptr) return nullptr;
    if (!h->own) return loaded().api.cs_insn_name(h->inner, insn_id);
    return provider().instruction_name(insn_id);
}

const char* CAPSTONE_API my_group_name(csh handle, unsigned int group_id) {
    Handle* h = handle_of(handle);
    if (h == nullptr) return nullptr;
    if (!h->own) return loaded().api.cs_group_name(h->inner, group_id);
    switch (group_id) {
        case CS_GRP_JUMP: return "jump";
        case CS_GRP_CALL: return "call";
        case CS_GRP_RET: return "ret";
        case CS_GRP_INT: return "int";
        case CS_GRP_IRET: return "iret";
        case CS_GRP_PRIVILEGE: return "privilege";
        case CS_GRP_BRANCH_RELATIVE: return "branch_relative";
        default: return nullptr;
    }
}

bool CAPSTONE_API my_insn_group(csh handle, const cs_insn* insn, unsigned int group_id) {
    Handle* h = handle_of(handle);
    if (h == nullptr || insn == nullptr) return false;
    if (!h->own) return loaded().api.cs_insn_group(h->inner, insn, group_id);
    if (insn->detail == nullptr) { h->error = CS_ERR_DETAIL; return false; }
    for (unsigned i = 0; i < insn->detail->groups_count; ++i) if (insn->detail->groups[i] == group_id) return true;
    return false;
}

bool CAPSTONE_API my_reg_read(csh handle, const cs_insn* insn, unsigned int reg_id) {
    Handle* h = handle_of(handle);
    if (h == nullptr || insn == nullptr) return false;
    if (!h->own) return loaded().api.cs_reg_read(h->inner, insn, reg_id);
    if (insn->detail == nullptr) { h->error = CS_ERR_DETAIL; return false; }
    for (unsigned i = 0; i < insn->detail->regs_read_count; ++i) if (insn->detail->regs_read[i] == reg_id) return true;
    return false;
}

bool CAPSTONE_API my_reg_write(csh handle, const cs_insn* insn, unsigned int reg_id) {
    Handle* h = handle_of(handle);
    if (h == nullptr || insn == nullptr) return false;
    if (!h->own) return loaded().api.cs_reg_write(h->inner, insn, reg_id);
    if (insn->detail == nullptr) { h->error = CS_ERR_DETAIL; return false; }
    for (unsigned i = 0; i < insn->detail->regs_write_count; ++i) if (insn->detail->regs_write[i] == reg_id) return true;
    return false;
}

int CAPSTONE_API my_op_count(csh handle, const cs_insn* insn, unsigned int op_type) {
    Handle* h = handle_of(handle);
    if (h == nullptr || insn == nullptr) return -1;
    if (!h->own) return loaded().api.cs_op_count(h->inner, insn, op_type);
    if (insn->detail == nullptr) { h->error = CS_ERR_DETAIL; return -1; }
    int n = 0;
    for (unsigned i = 0; i < insn->detail->x86.op_count; ++i) if (static_cast<unsigned>(insn->detail->x86.operands[i].type) == op_type) ++n;
    return n;
}

int CAPSTONE_API my_op_index(csh handle, const cs_insn* insn, unsigned int op_type, unsigned int position) {
    Handle* h = handle_of(handle);
    if (h == nullptr || insn == nullptr) return -1;
    if (!h->own) return loaded().api.cs_op_index(h->inner, insn, op_type, position);
    if (insn->detail == nullptr) { h->error = CS_ERR_DETAIL; return -1; }
    unsigned n = 0;
    for (unsigned i = 0; i < insn->detail->x86.op_count; ++i)
        if (static_cast<unsigned>(insn->detail->x86.operands[i].type) == op_type && ++n == position) return static_cast<int>(i);
    return -1;
}

cs_err CAPSTONE_API my_regs_access(csh handle, const cs_insn* insn, cs_regs regs_read, uint8_t* regs_read_count, cs_regs regs_write,
                                   uint8_t* regs_write_count) {
    Handle* h = handle_of(handle);
    if (h == nullptr) return CS_ERR_CSH;
    if (!h->own) return loaded().api.cs_regs_access(h->inner, insn, regs_read, regs_read_count, regs_write, regs_write_count);
    if (insn == nullptr || insn->detail == nullptr) return CS_ERR_DETAIL;
    provider().registers_accessed(*insn->detail, regs_read, regs_read_count, regs_write, regs_write_count);
    return CS_ERR_OK;
}

const Api& table() {
    static const Api api = [] {
        Api a;
        a.cs_version = my_version;
        a.cs_support = my_support;
        a.cs_open = my_open;
        a.cs_close = my_close;
        a.cs_option = my_option;
        a.cs_errno = my_errno;
        a.cs_strerror = my_strerror;
        a.cs_disasm = my_disasm;
        a.cs_free = my_free;
        a.cs_malloc = my_malloc;
        a.cs_disasm_iter = my_disasm_iter;
        a.cs_reg_name = my_reg_name;
        a.cs_insn_name = my_insn_name;
        a.cs_group_name = my_group_name;
        a.cs_insn_group = my_insn_group;
        a.cs_reg_read = my_reg_read;
        a.cs_reg_write = my_reg_write;
        a.cs_op_count = my_op_count;
        a.cs_op_index = my_op_index;
        a.cs_regs_access = my_regs_access;
        return a;
    }();
    return api;
}

}  // namespace

const Api& api() { return table(); }

void install_x86(const X86Provider& p) {
    static std::mutex lock;
    std::lock_guard<std::mutex> guard(lock);
    g_provider.store(new X86Provider(p), std::memory_order_release);   // (kept: handles opened before a second install still read it)
}
const DynLib& library() { return loaded().lib; }

void check(cs_err code, std::string_view what) {
    if (code == CS_ERR_OK) return;
    throw Error(std::format("{}: {} (capstone error {})", what, api().cs_strerror(code), static_cast<int>(code)));
}

Engine::Engine(cs_arch arch, cs_mode mode, EngineOptions options) {
    const Api& cs = api();
    check(cs.cs_open(arch, mode, &handle_), "cs_open");
    try {
        if (options.detail) check(cs.cs_option(handle_, CS_OPT_DETAIL, CS_OPT_ON), "cs_option");
    } catch (...) {
        close();
        throw;
    }
    if (options.slot) slot_ = cs.cs_malloc(handle_);
}

Engine::Engine(Engine&& other) noexcept : handle_(std::exchange(other.handle_, 0)), slot_(std::exchange(other.slot_, nullptr)) {}

Engine& Engine::operator=(Engine&& other) noexcept {
    if (this != &other) {
        close();
        handle_ = std::exchange(other.handle_, 0);
        slot_ = std::exchange(other.slot_, nullptr);
    }
    return *this;
}

Engine::~Engine() { close(); }

void Engine::close() noexcept {
    if (slot_ != nullptr) api().cs_free(slot_, 1);
    if (handle_ != 0) api().cs_close(&handle_);
    slot_ = nullptr;
    handle_ = 0;
}

std::string version_string() {
    int major = 0, minor = 0;
    api().cs_version(&major, &minor);
    return std::format("{}.{}", major, minor);
}

}  // namespace cb::disasm::capstone
