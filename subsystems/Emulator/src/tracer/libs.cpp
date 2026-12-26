// libs.cpp -- the recorder's Unicorn and Capstone tables (see libs.hpp).
#include "emulate/tracer/libs.hpp"

#include <mutex>

namespace cb::emulate::tracer {

namespace {

detail::Tables g_tables;
std::mutex g_set_lock;

}  // namespace

namespace detail {

// The tables in force, set once from the core DLLs on first use.
std::atomic<const Tables*> in_force{nullptr};

const Tables& init_tables() {
    std::lock_guard<std::mutex> hold(g_set_lock);
    if (const Tables* t = in_force.load(std::memory_order_acquire)) return *t;
    const auto& u = emu::unicorn::api();
    g_tables.uc = {u.uc_reg_read, u.uc_reg_write, u.uc_mem_read, u.uc_mem_write, u.uc_mem_map, u.uc_mem_unmap,
                   u.uc_emu_stop, u.uc_hook_add, u.uc_hook_del, u.uc_emu_start, u.uc_ctl, u.uc_mem_protect};
    const auto& c = disasm::capstone::api();
    g_tables.cs = {c.cs_open, c.cs_option, c.cs_disasm, c.cs_free, c.cs_reg_name, c.cs_regs_access};
    in_force.store(&g_tables, std::memory_order_release);
    return g_tables;
}

}  // namespace detail

}  // namespace cb::emulate::tracer
