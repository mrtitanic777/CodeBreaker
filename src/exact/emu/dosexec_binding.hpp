// exact/emu/dosexec_binding.hpp -- the DOS executive runs on the program's one Unicorn binding.
//
// The executive (exact/emu/dosexec) is built apart, as plain C++17 that includes no CodeBreaker header, so it cannot call
// core/unicorn_api.hpp itself: it is handed the table's functions (cbd_init). This is that handing-over, for the two callers that start an
// executive (exact/emu/dos.cpp and port/verify.cpp). The uc_open, uc_close and mapping calls handed over are the locked ones of the table.
#pragma once

#include "core/unicorn_api.hpp"
#include "exact/emu/dosexec/cbdos.h"

namespace cb::exact::emu {

// Hand the executive core's Unicorn table. NotFoundError when the library or one of its functions is missing (see unicorn::api()).
inline void bind_dosexec_to_unicorn() {
    const cb::emu::unicorn::Api& api = cb::emu::unicorn::api();
    cbd_unicorn table{};
    table.open = api.uc_open;
    table.close = api.uc_close;
    table.reg_read = api.uc_reg_read;
    table.reg_write = api.uc_reg_write;
    table.mem_read = api.uc_mem_read;
    table.mem_write = api.uc_mem_write;
    table.ctl = api.uc_ctl;
    table.mem_map = api.uc_mem_map;
    table.mem_map_ptr = api.uc_mem_map_ptr;
    table.emu_start = api.uc_emu_start;
    table.emu_stop = api.uc_emu_stop;
    table.hook_add = api.uc_hook_add;
    table.context_alloc = api.uc_context_alloc;
    table.context_save = api.uc_context_save;
    table.context_restore = api.uc_context_restore;
    table.strerror = api.uc_strerror;
    cbd_init(&table);
}

}  // namespace cb::exact::emu
