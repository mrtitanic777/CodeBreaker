// libs.hpp -- Unicorn and Capstone, as the recorder calls them.
//
// The entry points are the prebuilt DLLs' of core (unicorn_api, capstone_api).
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>

#include "core/capstone_api.hpp"
#include "core/unicorn_api.hpp"

namespace cb::emulate::tracer {

struct UcLib {
    decltype(&uc_reg_read) reg_read = nullptr;
    decltype(&uc_reg_write) reg_write = nullptr;
    decltype(&uc_mem_read) mem_read = nullptr;
    decltype(&uc_mem_write) mem_write = nullptr;
    decltype(&uc_mem_map) mem_map = nullptr;
    decltype(&uc_mem_unmap) mem_unmap = nullptr;
    decltype(&uc_emu_stop) emu_stop = nullptr;
    decltype(&uc_hook_add) hook_add = nullptr;
    decltype(&uc_hook_del) hook_del = nullptr;
    decltype(&uc_emu_start) emu_start = nullptr;
    decltype(&uc_ctl) ctl = nullptr;
    decltype(&uc_mem_protect) mem_protect = nullptr;
};

struct CsLib {
    decltype(&cs_open) open = nullptr;
    decltype(&cs_option) option = nullptr;
    decltype(&cs_disasm) disasm = nullptr;
    decltype(&cs_free) free = nullptr;
    decltype(&cs_reg_name) reg_name = nullptr;
    decltype(&cs_regs_access) regs_access = nullptr;
};

namespace detail {
struct Tables {
    UcLib uc;
    CsLib cs;
};
extern std::atomic<const Tables*> in_force;   // set once; read on every hook of every run
const Tables& init_tables();                  // the core DLLs' tables, made on first use
}  // namespace detail

// The tables in force: the core DLLs'. One acquire load on the fast path.
inline const UcLib& ucl() {
    const detail::Tables* t = detail::in_force.load(std::memory_order_acquire);
    return (t != nullptr ? *t : detail::init_tables()).uc;
}
inline const CsLib& csl() {
    const detail::Tables* t = detail::in_force.load(std::memory_order_acquire);
    return (t != nullptr ? *t : detail::init_tables()).cs;
}

// A register as the recorder reads it (a uint64 the value is read into, zero first).
inline std::uint64_t reg(uc_engine* engine, int id) {
    std::uint64_t v[8] = {0};                    // (room for any register class: only v[0] is used)
    ucl().reg_read(engine, id, v);
    return v[0];
}

// Whether what ran last, up to `ran_to`, was a relative jump or call back past address 0, to `address` in the last page of the 32-bit addresses, where
// nothing is: the run ends there. Unicorn makes a 64-bit address of such a target, and takes it for one it has at hand once a hook has mapped the
// page: it then ended the run, or read through what was left of a table and crashed, by the time of day. A call there through a pointer does no harm.
inline bool jumped_past_0(uc_engine* engine, uc_mem_type type, std::uint64_t address, std::uint64_t ran_to) {
    if (type != UC_MEM_FETCH_UNMAPPED || (address & 0xFFFFF000u) != 0xFFFFF000u) return false;
    std::uint8_t b[6] = {};
    for (std::uint64_t size : {std::uint64_t{6}, std::uint64_t{5}, std::uint64_t{2}})   // (the longer ones may begin before what is mapped)
        if (ran_to >= size && ucl().mem_read(engine, ran_to - size, b + 6 - size, size) == UC_ERR_OK) break;
    const auto goes_there = [&](std::int32_t by) { return static_cast<std::uint32_t>(ran_to + static_cast<std::uint32_t>(by)) == static_cast<std::uint32_t>(address); };
    const bool near_one = b[1] == 0xE8 || b[1] == 0xE9 || (b[0] == 0x0F && (b[1] & 0xF0) == 0x80);
    if (near_one && goes_there(static_cast<std::int32_t>(b[2] | b[3] << 8 | b[4] << 16 | static_cast<std::uint32_t>(b[5]) << 24))) return true;
    const bool short_one = b[4] == 0xEB || (b[4] & 0xF0) == 0x70 || (b[4] >= 0xE0 && b[4] <= 0xE3);
    return short_one && goes_there(static_cast<std::int8_t>(b[5]));
}

inline void set_reg(uc_engine* engine, int id, std::uint64_t value) {
    std::uint64_t v[8] = {value};
    ucl().reg_write(engine, id, v);
}

inline bool read32(uc_engine* engine, std::uint64_t address, std::uint32_t& out) {
    std::uint8_t b[4];
    if (ucl().mem_read(engine, address, b, 4) != UC_ERR_OK) return false;
    out = std::uint32_t(b[0]) | std::uint32_t(b[1]) << 8 | std::uint32_t(b[2]) << 16 | std::uint32_t(b[3]) << 24;
    return true;
}

inline std::uint64_t little(const std::uint8_t* b, std::size_t n) {
    std::uint64_t v = 0;
    for (std::size_t i = 0; i < n && i < 8; i++) v |= std::uint64_t(b[i]) << (8 * i);
    return v;
}

}  // namespace cb::emulate::tracer
