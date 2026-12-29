#include "decompile/capstone_provider.hpp"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "base/config.hpp"
#include "core/capstone_api.hpp"
#include "core/env.hpp"
#include "core/parallel.hpp"
#include "decompile/engine/capstone_risc.hh"
#include "decompile/engine/capstone_x86.hh"
#include "decompile/engine/sleigh_reader.hh"

namespace cb::decompile {

namespace {

namespace sl = sleigh;
namespace cx = sleigh::capstone_x86;
namespace cr = sleigh::capstone_risc;

std::filesystem::path languages() {
    if (const auto env = cb::env::path("CB_LANGUAGES_DIR")) return *env;
    return config::current().checkout_root() / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
}

// ---- which reader: x86 by its width, the others by their instruction set ---------------------------------------------------------

// The instruction sets, one reader each per thread: x86's three widths, then capstone_risc's.
enum class Lane { X86_16, X86_32, X86_64, Ppc32, Ppc64, Arm, Thumb, A64 };
constexpr std::size_t kLanes = 8;

std::optional<Lane> lane_of(cs_arch arch, cs_mode mode) {
    switch (arch) {
        case CS_ARCH_X86:
            if (mode == CS_MODE_16) return Lane::X86_16;
            if (mode == CS_MODE_32) return Lane::X86_32;
            if (mode == CS_MODE_64) return Lane::X86_64;
            return std::nullopt;
        case CS_ARCH_PPC:
            // big-endian only (the descriptions are), and not the units Capstone reads in modes of their own (QPX, SPE, paired single)
            if ((mode & CS_MODE_BIG_ENDIAN) == 0 || (mode & (CS_MODE_QPX | CS_MODE_SPE | CS_MODE_PS)) != 0) return std::nullopt;
            if ((mode & CS_MODE_64) != 0) return Lane::Ppc64;
            if ((mode & CS_MODE_32) != 0) return Lane::Ppc32;
            return std::nullopt;
        case CS_ARCH_ARM:
            if ((mode & CS_MODE_BIG_ENDIAN) != 0) return std::nullopt;
            return (mode & CS_MODE_THUMB) != 0 ? Lane::Thumb : Lane::Arm;
        case CS_ARCH_ARM64:
            if ((mode & CS_MODE_BIG_ENDIAN) != 0) return std::nullopt;
            return Lane::A64;
        default: return std::nullopt;
    }
}

bool is_x86(Lane lane) { return lane == Lane::X86_16 || lane == Lane::X86_32 || lane == Lane::X86_64; }
unsigned x86_bits(Lane lane) { return lane == Lane::X86_16 ? 16 : lane == Lane::X86_32 ? 32 : 64; }

cr::Isa isa_of(Lane lane) {
    switch (lane) {
        case Lane::Ppc32: return cr::Isa::Ppc32;
        case Lane::Ppc64: return cr::Isa::Ppc64;
        case Lane::Arm: return cr::Isa::Arm;
        case Lane::Thumb: return cr::Isa::Thumb;
        default: return cr::Isa::A64;
    }
}

// A reader per thread and lane: reading a description costs more than any listing, and a reader holds the translator's state.
const sl::Reader* reader(Lane lane) {
    thread_local std::unique_ptr<sl::Reader> readers[kLanes];
    thread_local bool failed[kLanes]{};
    auto& r = readers[static_cast<std::size_t>(lane)];
    if (!r && !failed[static_cast<std::size_t>(lane)]) {
        try {
            const std::filesystem::path dir = languages();
            switch (lane) {
                case Lane::X86_64:
                    r = std::make_unique<sl::Reader>(dir / "x86-64.sla", std::vector<std::pair<std::string, int>>{{"longMode", 1}, {"bit64", 1}, {"addrsize", 2}, {"opsize", 1}});
                    break;
                case Lane::X86_32: r = std::make_unique<sl::Reader>(dir / "x86.sla", std::vector<std::pair<std::string, int>>{{"addrsize", 1}, {"opsize", 1}}); break;
                case Lane::X86_16: r = std::make_unique<sl::Reader>(dir / "x86.sla", std::vector<std::pair<std::string, int>>{{"addrsize", 0}, {"opsize", 0}}); break;
                default: {
                    const cr::Isa isa = isa_of(lane);
                    r = std::make_unique<sl::Reader>(dir / cr::sla_name(isa), cr::context(isa));
                    // one instruction at a time, as Capstone reads it: what a BLX sets for its target (Thumb) is not kept
                    r->keep_context_changes(false);
                    break;
                }
            }
            if (parallel::little_memory()) r->use_tables(false);
        } catch (const std::exception&) {
            failed[static_cast<std::size_t>(lane)] = true;
            return nullptr;
        }
    }
    return r.get();
}

bool ready(cs_arch arch, cs_mode mode) {
    const std::optional<Lane> lane = lane_of(arch, mode);
    return lane && reader(*lane) != nullptr;
}

// The part of cs_detail an architecture fills: the registers and groups before the union, then the union's member for it.
std::size_t detail_bytes(Lane lane, const cs_detail& d) {
    const char* start = reinterpret_cast<const char*>(&d);
    const char* end = nullptr;
    switch (lane) {
        case Lane::Ppc32:
        case Lane::Ppc64: end = reinterpret_cast<const char*>(&d.ppc + 1); break;
        case Lane::Arm:
        case Lane::Thumb: end = reinterpret_cast<const char*>(&d.arm + 1); break;
        case Lane::A64: end = reinterpret_cast<const char*>(&d.arm64 + 1); break;
        default: end = reinterpret_cast<const char*>(&d.x86 + 1); break;
    }
    return static_cast<std::size_t>(end - start);
}

// Instructions already read, by their bytes: an instruction is decided by its own bytes, so one met again (a push, a load from the
// frame) is copied, not read again. Only those that do not depend on where they are (no branch target), a few thousand per thread and
// lane (cleared when full).
struct Kept {
    unsigned id = 0;
    std::uint16_t size = 0;
    char mnemonic[CS_MNEMONIC_SIZE]{};
    char op_str[160]{};
    bool has_detail = false;
    std::vector<char> detail;   // detail_bytes of it
};
constexpr std::size_t kKeep = 8192;

std::unordered_map<std::string, Kept>& kept(Lane lane) {
    thread_local std::unordered_map<std::string, Kept> by_lane[kLanes];
    return by_lane[static_cast<std::size_t>(lane)];
}

bool decode(cs_arch arch, cs_mode mode, bool detail, const std::uint8_t* code, std::size_t size, std::uint64_t address, cs_insn* insn) {
    const std::optional<Lane> lane_found = lane_of(arch, mode);
    if (!lane_found) return false;
    const Lane lane = *lane_found;
    const std::size_t longest = is_x86(lane) ? 15 : 4;
    // (`wait` is an instruction of its own, as Capstone has it. The descriptions have it as one with the floating-point instruction behind it too: which of
    // the two was given depended on whether a `wait` had been read before, and the assembler makes emulator fix-ups of `fdisi` and the like)
    const std::size_t window = is_x86(lane) && size != 0 && code[0] == 0x9B ? 1 : size < 16 ? size : 16;
    auto& cache = kept(lane);
    for (std::size_t n = is_x86(lane) ? 1 : 2; n <= window && n <= longest; n += is_x86(lane) ? 1 : 2) {
        const auto hit = cache.find(std::string(reinterpret_cast<const char*>(code), n));
        if (hit == cache.end()) continue;
        const Kept& k = hit->second;
        if (detail && insn->detail != nullptr && !k.has_detail) break;   // (read again, with its detail this time)
        insn->id = k.id;
        insn->address = address;
        insn->size = k.size;
        std::memset(insn->bytes, 0, sizeof insn->bytes);
        std::memcpy(insn->bytes, code, k.size);
        std::memcpy(insn->mnemonic, k.mnemonic, sizeof insn->mnemonic);
        std::memcpy(insn->op_str, k.op_str, sizeof insn->op_str);
        if (detail && insn->detail != nullptr) {
            std::memset(insn->detail, 0, sizeof *insn->detail);
            std::memcpy(insn->detail, k.detail.data(), k.detail.size());
        }
        return true;
    }
    const sl::Reader* r = reader(lane);
    if (r == nullptr) return false;
    const std::size_t read_window = is_x86(lane) ? window : (size < 4 ? size : 4);
    const sl::Detail d = r->detail(code, read_window, address, address);
    if (d.instruction.length == 0 || d.instruction.length > read_window) return false;
    std::string mnemonic, op_str;
    if (is_x86(lane)) {
        const cx::Text t = cx::text(d, code, x86_bits(lane));
        insn->id = t.id;
        mnemonic = t.mnemonic, op_str = t.op_str;
        if (detail && insn->detail != nullptr) cx::fill_detail(d, t, code, x86_bits(lane), insn->detail);
    } else {
        const cr::Isa isa = isa_of(lane);
        const cr::Printed p = cr::print(isa, d, code, address);
        if (!p.ok) return false;   // (an instruction Capstone does not read)
        insn->id = p.id;
        mnemonic = p.mnemonic, op_str = p.op_str;
        if (detail && insn->detail != nullptr) cr::fill_detail(isa, d, p, code, address, insn->detail);
    }
    insn->address = address;
    insn->size = static_cast<std::uint16_t>(d.instruction.length);
    std::memset(insn->bytes, 0, sizeof insn->bytes);
    std::memcpy(insn->bytes, code, d.instruction.length < sizeof insn->bytes ? d.instruction.length : sizeof insn->bytes);
    std::snprintf(insn->mnemonic, sizeof insn->mnemonic, "%s", mnemonic.c_str());
    std::snprintf(insn->op_str, sizeof insn->op_str, "%s", op_str.c_str());
    if (d.instruction.flow == sl::Flow::Next) {
        if (cache.size() >= kKeep) cache.clear();
        Kept& k = cache[std::string(reinterpret_cast<const char*>(code), d.instruction.length)];
        k.id = insn->id;
        k.size = insn->size;
        std::memcpy(k.mnemonic, insn->mnemonic, sizeof k.mnemonic);
        std::memcpy(k.op_str, insn->op_str, sizeof k.op_str);
        k.has_detail = detail && insn->detail != nullptr;
        if (k.has_detail) k.detail.assign(reinterpret_cast<const char*>(insn->detail), reinterpret_cast<const char*>(insn->detail) + detail_bytes(lane, *insn->detail));
        else k.detail.clear();
    }
    return true;
}

const char* register_name(cs_arch arch, cs_mode mode, unsigned id) {
    const std::optional<Lane> lane = lane_of(arch, mode);
    if (!lane) return nullptr;
    if (is_x86(*lane)) {
        if (id == X86_REG_EFLAGS) return *lane == Lane::X86_64 ? "rflags" : *lane == Lane::X86_32 ? "eflags" : "flags";   // (Capstone names it by the mode)
        return cx::register_name(id);
    }
    return cr::register_name(isa_of(*lane), id);
}

const char* instruction_name(cs_arch arch, unsigned id) {
    switch (arch) {
        case CS_ARCH_X86: return cx::instruction_name(id);
        case CS_ARCH_PPC: return cr::instruction_name(cr::Isa::Ppc32, id);
        case CS_ARCH_ARM: return cr::instruction_name(cr::Isa::Arm, id);
        case CS_ARCH_ARM64: return cr::instruction_name(cr::Isa::A64, id);
        default: return nullptr;
    }
}

const char* group_name(cs_arch arch, unsigned id) {
    switch (arch) {
        case CS_ARCH_PPC: return cr::group_name(cr::Isa::Ppc32, id);
        case CS_ARCH_ARM: return cr::group_name(cr::Isa::Arm, id);
        case CS_ARCH_ARM64: return cr::group_name(cr::Isa::A64, id);
        default: return nullptr;   // (x86: the generic groups only, as before)
    }
}

// ARM's and AArch64's cs_regs_access, as Capstone's ARM_reg_access and AArch64_reg_access make it: the implicit registers, then each
// register operand by its access and each memory operand's base and index as read (its base written too with writeback).
template <typename Op, typename Arch>
void operand_registers(const Arch& a, bool writeback, std::uint16_t* read, std::uint8_t& nr, std::uint16_t* written, std::uint8_t& nw) {
    auto add = [](std::uint16_t* list, std::uint8_t& n, unsigned reg) {
        for (unsigned i = 0; i < n; ++i)
            if (list[i] == reg) return;
        list[n++] = static_cast<std::uint16_t>(reg);
    };
    for (unsigned i = 0; i < a.op_count; ++i) {
        const Op& op = a.operands[i];
        if (static_cast<int>(op.type) == 1) {   // REG
            if (op.access & CS_AC_READ) add(read, nr, op.reg);
            if (op.access & CS_AC_WRITE) add(written, nw, op.reg);
        } else if (static_cast<int>(op.type) == 3) {   // MEM
            if (op.mem.base != 0) add(read, nr, op.mem.base);
            if (op.mem.index != 0) add(read, nr, op.mem.index);
            if (writeback && op.mem.base != 0) add(written, nw, op.mem.base);
        }
    }
}

bool registers_accessed(cs_arch arch, const cs_detail& d, std::uint16_t* read, std::uint8_t* read_count, std::uint16_t* written, std::uint8_t* written_count) {
    if (arch == CS_ARCH_X86) {
        cx::registers_accessed(d, read, read_count, written, written_count);
        return true;
    }
    if (arch != CS_ARCH_ARM && arch != CS_ARCH_ARM64) return false;   // (Capstone has none for PowerPC)
    std::uint8_t nr = d.regs_read_count, nw = d.regs_write_count;
    std::memcpy(read, d.regs_read, nr * sizeof d.regs_read[0]);
    std::memcpy(written, d.regs_write, nw * sizeof d.regs_write[0]);
    if (arch == CS_ARCH_ARM) operand_registers<cs_arm_op>(d.arm, d.arm.writeback, read, nr, written, nw);
    else operand_registers<cs_arm64_op>(d.arm64, d.arm64.writeback, read, nr, written, nw);
    *read_count = nr;
    *written_count = nw;
    return true;
}

}  // namespace

void install_capstone_provider() {
    disasm::capstone::Provider p;
    p.ready = ready;
    p.decode = decode;
    p.register_name = register_name;
    p.instruction_name = instruction_name;
    p.group_name = group_name;
    p.registers_accessed = registers_accessed;
    disasm::capstone::install(p);
}

}  // namespace cb::decompile
