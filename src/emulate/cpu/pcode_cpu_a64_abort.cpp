// cb-unity: alone (file-local names that other files in a batch also use)
// emulate/cpu/pcode_cpu_a64_abort.cpp -- see pcode_cpu_a64_abort.hpp.
#include "emulate/cpu/pcode_cpu_a64_abort.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <format>

namespace cb::emulate::pcode_cpu::a64abort {

namespace ea = cb::emulate::a64;
namespace da = cb::decompile::a64;

namespace {

using u32 = std::uint32_t;
using u64 = std::uint64_t;
using i64 = std::int64_t;
using B16 = std::array<std::uint8_t, 16>;

u64 sx(u64 v, unsigned width) {
    if (width >= 64) return v;
    const u64 m = 1ull << (width - 1);
    return ((v & ((1ull << width) - 1)) ^ m) - m;
}

u64 mask_of(bool is64) { return is64 ? ~0ull : 0xFFFFFFFFull; }

B16 to_b(const ea::V128& v) {
    B16 b;
    std::memcpy(b.data(), &v.lo, 8);
    std::memcpy(b.data() + 8, &v.hi, 8);
    return b;
}

ea::V128 from_b(const B16& b) {
    ea::V128 v;
    std::memcpy(&v.lo, b.data(), 8);
    std::memcpy(&v.hi, b.data() + 8, 8);
    return v;
}

u64 get(const B16& b, unsigned element_bytes, unsigned index) {
    u64 v = 0;
    std::memcpy(&v, b.data() + index * element_bytes, element_bytes);
    return v;
}

void put(B16& b, unsigned element_bytes, unsigned index, u64 v) { std::memcpy(b.data() + index * element_bytes, &v, element_bytes); }

std::string abort_text(const char* what, u64 address) { return std::format("data abort: {} at {:#x}", what, address); }

}  // namespace

bool handles(da::Op op) {
    switch (op) {
        case da::Op::LdStImm: case da::Op::LdStReg: case da::Op::LdLit: case da::Op::LdStPair: case da::Op::LdStExcl: case da::Op::LdStAtomic: case da::Op::SimdLdStMulti:
        case da::Op::SimdLdStSingle: case da::Op::Sys: return true;
        default: return false;
    }
}

std::optional<std::string> run(ea::Cpu& cpu, const da::Insn& insn) {
    ea::Registers& R = cpu.regs;
    ea::Memory& memory = cpu.memory();
    const u32 w = insn.word;
    const auto bits = [&](unsigned pos, unsigned width) -> u32 { return (w >> pos) & (width >= 32 ? 0xFFFFFFFFu : ((1u << width) - 1)); };
    const unsigned rd = bits(0, 5), rn = bits(5, 5), rm = bits(16, 5);
    const auto X = [&](unsigned n) -> u64 { return n == 31 ? 0 : R.x[n]; };
    const auto XSP = [&](unsigned n) -> u64 { return n == 31 ? R.sp : R.x[n]; };
    const auto setX = [&](unsigned n, u64 v, bool is64) {
        if (n != 31) R.x[n] = v & mask_of(is64);
    };
    const auto setXSP = [&](unsigned n, u64 v, bool is64) {
        if (n == 31) R.sp = v & mask_of(is64);
        else R.x[n] = v & mask_of(is64);
    };
    const auto fault_read = [&](u64 addr) { return std::optional<std::string>(abort_text("read", addr)); };
    const auto fault_write = [&](u64 addr) { return std::optional<std::string>(abort_text(memory.mapped(addr) ? "write to read-only memory" : "write", addr)); };
    const auto fault_simd = [&](u64 addr) { return std::optional<std::string>(std::format("data abort: simd access at {:#x}", addr)); };
    const auto done = [&]() -> std::optional<std::string> {
        R.pc += 4;
        return std::nullopt;
    };

    switch (insn.op) {
        case da::Op::Sys: {
            if (insn.mnemonic == "dc" && da::text(insn).starts_with("dc zva")) {
                const u64 base = X(rd) & ~u64{63};
                const std::uint8_t zero[64] = {};
                if (!memory.write_bytes(base, zero, 64)) return fault_write(base);
            }
            return done();
        }
        case da::Op::LdStImm:
        case da::Op::LdStReg: {
            const unsigned size = bits(30, 2), opc = bits(22, 2);
            const bool simd = bits(26, 1);
            u64 addr = XSP(rn);
            bool writeback = false;
            u64 new_base = 0;
            if (insn.op == da::Op::LdStReg) {
                const unsigned option = bits(13, 3);
                u64 off = X(rm);
                if ((option & 3) == 2) off = option & 4 ? sx(off, 32) : off & 0xFFFFFFFFull;
                if (bits(12, 1)) off <<= (simd && opc >= 2 ? 4 : size);
                addr += off;
            } else if (bits(24, 1)) {
                addr += static_cast<u64>(bits(10, 12)) << (simd && opc >= 2 ? 4 : size);
            } else {
                const i64 imm = static_cast<i64>(sx(bits(12, 9), 9));
                const unsigned mode = bits(10, 2);
                if (mode == 1) {
                    new_base = addr + static_cast<u64>(imm);
                    writeback = true;
                } else if (mode == 3) {
                    addr += static_cast<u64>(imm);
                    new_base = addr;
                    writeback = true;
                } else {
                    addr += static_cast<u64>(imm);
                }
            }
            bool is_load, signed_load = false, to64 = true;
            unsigned bytes = 1u << size;
            if (simd) {
                is_load = opc & 1;
                if (opc >= 2) bytes = 16;
            } else {
                is_load = opc != 0;
                if (opc >= 2) {
                    if (size == 3) return done();   // prfm: no effect
                    signed_load = true;
                    to64 = opc == 2;
                }
            }
            if (is_load) {
                if (bytes == 16) {
                    std::uint8_t b[16];
                    if (!memory.read_bytes(addr, 16, b)) return fault_read(addr);
                    std::memcpy(&R.v[rd].lo, b, 8);
                    std::memcpy(&R.v[rd].hi, b + 8, 8);
                } else {
                    u64 v;
                    if (!memory.read(addr, bytes, v)) return fault_read(addr);
                    if (simd) R.v[rd] = {v, 0};
                    else setX(rd, signed_load ? sx(v, 8 * bytes) : v, signed_load ? to64 : size == 3);
                }
            } else if (bytes == 16) {
                const B16 b = to_b(R.v[rd]);
                if (!memory.write_bytes(addr, b.data(), 16)) return fault_write(addr);
            } else {
                const u64 v = simd ? R.v[rd].lo : X(rd);
                if (!memory.write(addr, bytes, v)) return fault_write(addr);
            }
            if (writeback) setXSP(rn, new_base, true);
            return done();
        }
        case da::Op::LdLit: {
            const u64 addr = R.pc + sx(bits(5, 19), 19) * 4;
            const unsigned opc = bits(30, 2);
            if (bits(26, 1)) {
                if (opc == 2) {
                    std::uint8_t b[16];
                    if (!memory.read_bytes(addr, 16, b)) return fault_read(addr);
                    std::memcpy(&R.v[rd].lo, b, 8);
                    std::memcpy(&R.v[rd].hi, b + 8, 8);
                } else {
                    u64 v;
                    if (!memory.read(addr, opc == 0 ? 4 : 8, v)) return fault_read(addr);
                    R.v[rd] = {v, 0};
                }
            } else if (opc != 3) {
                u64 v;
                if (!memory.read(addr, opc == 0 ? 4 : 8, v)) return fault_read(addr);
                setX(rd, opc == 2 ? sx(v, 32) : v, opc != 0);
            }
            return done();
        }
        case da::Op::LdStPair: {
            const unsigned opc = bits(30, 2), mode = bits(23, 2);
            const bool simd = bits(26, 1), is_load = bits(22, 1);
            const unsigned scale = simd ? 2 + opc : (opc == 2 ? 3 : 2);
            const unsigned bytes = 1u << scale;
            const unsigned rt2 = bits(10, 5);
            const i64 imm = static_cast<i64>(sx(bits(15, 7), 7)) * static_cast<i64>(bytes);
            u64 addr = XSP(rn);
            const u64 base_after = addr + static_cast<u64>(imm);
            if (mode != 1) addr += static_cast<u64>(imm);
            const auto one = [&](unsigned reg, u64 at) -> std::optional<std::string> {
                if (is_load) {
                    if (bytes == 16) {
                        std::uint8_t b[16];
                        if (!memory.read_bytes(at, 16, b)) return fault_read(at);
                        std::memcpy(&R.v[reg].lo, b, 8);
                        std::memcpy(&R.v[reg].hi, b + 8, 8);
                    } else {
                        u64 v;
                        if (!memory.read(at, bytes, v)) return fault_read(at);
                        if (simd) R.v[reg] = {v, 0};
                        else setX(reg, opc == 1 ? sx(v, 32) : v, opc != 0);
                    }
                } else if (bytes == 16) {
                    const B16 b = to_b(R.v[reg]);
                    if (!memory.write_bytes(at, b.data(), 16)) return fault_write(at);
                } else if (!memory.write(at, bytes, simd ? R.v[reg].lo : X(reg))) {
                    return fault_write(at);
                }
                return std::nullopt;
            };
            if (auto e = one(rd, addr)) return e;
            if (auto e = one(rt2, addr + bytes)) return e;
            if (mode == 1 || mode == 3) setXSP(rn, mode == 1 ? base_after : addr, true);
            return done();
        }
        case da::Op::LdStExcl: {
            const unsigned size = bits(30, 2);
            const bool o2 = bits(23, 1), is_load = bits(22, 1), pair = bits(21, 1);
            const unsigned bytes = 1u << size, rs = bits(16, 5), rt2 = bits(10, 5);
            const u64 addr = XSP(rn);
            const unsigned count = pair ? 2 : 1;
            if (is_load) {
                for (unsigned i = 0; i < count; ++i) {
                    u64 v;
                    if (!memory.read(addr + i * bytes, bytes, v)) return fault_read(addr + i * bytes);
                    setX(i ? rt2 : rd, v, size == 3);
                }
                if (!o2 || pair) cpu.set_monitor(true, addr);
            } else {
                bool ok = true;
                if (!o2 || pair) {
                    ok = cpu.monitor_set() && cpu.monitor_address() == addr;
                    cpu.set_monitor(false, 0);
                }
                if (ok) {
                    for (unsigned i = 0; i < count; ++i)
                        if (!memory.write(addr + i * bytes, bytes, X(i ? rt2 : rd))) return fault_write(addr + i * bytes);
                }
                if (!o2 || pair) setX(rs, ok ? 0 : 1, false);
            }
            return done();
        }
        case da::Op::LdStAtomic: {   // CAS{A}{L}{B,H} and CASP{A}{L}: compare Rs (and Rs+1) with memory, store Rt (and Rt+1) if equal, and put what memory held in Rs (and Rs+1)
            const bool pair = bits(23, 1) == 0;
            const unsigned size = pair ? 2 + bits(30, 1) : bits(30, 2);
            const unsigned bytes = 1u << size, rs = bits(16, 5), count = pair ? 2 : 1;
            if (pair && (((rs | rd) & 1) != 0)) return std::format("undefined instruction {:08x} at {:#x}", w, R.pc);
            const u64 mask = bytes == 8 ? ~0ull : (1ull << (8 * bytes)) - 1;
            const u64 addr = XSP(rn);
            u64 old[2] = {0, 0};
            bool equal = true;
            for (unsigned i = 0; i < count; ++i) {
                if (!memory.read(addr + i * bytes, bytes, old[i])) return fault_read(addr + i * bytes);
                equal = equal && (X(rs + i) & mask) == old[i];
            }
            if (equal)
                for (unsigned i = 0; i < count; ++i)
                    if (!memory.write(addr + i * bytes, bytes, X(rd + i) & mask)) return fault_write(addr + i * bytes);
            for (unsigned i = 0; i < count; ++i) setX(rs + i, old[i], size == 3);
            return done();
        }
        case da::Op::SimdLdStMulti: {
            const bool q = bits(30, 1) != 0;
            const unsigned data = q ? 16 : 8;
            const unsigned opcode = bits(12, 4), t = rd;
            const bool load = bits(22, 1) != 0;
            const unsigned ebytes = 1u << bits(10, 2), el = data / ebytes;
            unsigned rpt, selem;
            switch (opcode) {
                case 0: rpt = 1; selem = 4; break;
                case 2: rpt = 4; selem = 1; break;
                case 4: rpt = 1; selem = 3; break;
                case 6: rpt = 3; selem = 1; break;
                case 7: rpt = 1; selem = 1; break;
                case 8: rpt = 1; selem = 2; break;
                default: rpt = 2; selem = 1; break;
            }
            u64 addr = XSP(rn);
            const u64 start = addr;
            std::array<B16, 32> regs;   // (a load fills these and commits them all when every element came)
            for (unsigned r = 0; r < 32; ++r) regs[r] = to_b(R.v[r]);
            for (unsigned r = 0; r < rpt; ++r)
                for (unsigned e = 0; e < el; ++e)
                    for (unsigned s = 0; s < selem; ++s) {
                        const unsigned reg = (t + r + s) % 32;
                        if (load) {
                            u64 v;
                            if (!memory.read(addr, ebytes, v)) return fault_simd(addr);
                            put(regs[reg], ebytes, e, v);
                        } else if (!memory.write(addr, ebytes, get(regs[reg], ebytes, e))) {
                            return fault_simd(addr);
                        }
                        addr += ebytes;
                    }
            if (load)
                for (unsigned r = 0; r < rpt; ++r)
                    for (unsigned s = 0; s < selem; ++s) {
                        B16 x = regs[(t + r + s) % 32];
                        if (!q) std::fill(x.begin() + 8, x.end(), std::uint8_t{0});
                        R.v[(t + r + s) % 32] = from_b(x);
                    }
            if ((w >> 23) & 1) setXSP(rn, rm == 31 ? start + static_cast<u64>(rpt) * selem * data : start + R.x[rm], true);
            return done();
        }
        case da::Op::SimdLdStSingle: {
            const bool q = bits(30, 1) != 0;
            const unsigned data = q ? 16 : 8;
            const bool load = bits(22, 1) != 0, r_bit = bits(21, 1) != 0, replicate = bits(13, 3) >= 6;
            const unsigned opc3 = bits(13, 3), s_bit = bits(12, 1), ls = bits(10, 2);
            const unsigned selem = ((opc3 & 1u) << 1 | (r_bit ? 1u : 0u)) + 1;
            unsigned ebytes, index = 0;
            if (replicate) {
                ebytes = 1u << ls;
            } else {
                const unsigned scale = opc3 >> 1;
                if (scale == 0) {
                    ebytes = 1;
                    index = static_cast<unsigned>(q) << 3 | s_bit << 2 | ls;
                } else if (scale == 1) {
                    ebytes = 2;
                    index = static_cast<unsigned>(q) << 2 | s_bit << 1 | (ls >> 1);
                } else if (ls == 0) {
                    ebytes = 4;
                    index = static_cast<unsigned>(q) << 1 | s_bit;
                } else {
                    ebytes = 8;
                    index = static_cast<unsigned>(q);
                }
            }
            u64 addr = XSP(rn);
            const u64 start = addr;
            for (unsigned s = 0; s < selem; ++s) {
                const unsigned reg = (rd + s) % 32;
                B16 x = to_b(R.v[reg]);
                if (replicate) {
                    u64 v;
                    if (!memory.read(addr, ebytes, v)) return fault_simd(addr);
                    for (unsigned e = 0; e < data / ebytes; ++e) put(x, ebytes, e, v);
                    if (!q) std::fill(x.begin() + 8, x.end(), std::uint8_t{0});
                    R.v[reg] = from_b(x);
                } else if (load) {
                    u64 v;
                    if (!memory.read(addr, ebytes, v)) return fault_simd(addr);
                    put(x, ebytes, index, v);
                    R.v[reg] = from_b(x);
                } else if (!memory.write(addr, ebytes, get(x, ebytes, index))) {
                    return fault_simd(addr);
                }
                addr += ebytes;
            }
            if ((w >> 23) & 1) setXSP(rn, start + (rm == 31 ? static_cast<u64>(selem) * ebytes : R.x[rm]), true);
            return done();
        }
        default: return std::format("not a memory instruction: {} at {:#x}", std::string(insn.mnemonic), R.pc);
    }
}

}  // namespace cb::emulate::pcode_cpu::a64abort
