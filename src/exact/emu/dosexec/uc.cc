// uc.cc -- Unicorn's entry points in the library the caller names (LoadLibraryW, or dlopen elsewhere, of a path
// already loaded hands back that same module), so a run here uses the very Unicorn the rest of the program uses.
#include "exact/emu/dosexec/dosexec.h"

#include <cstdio>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
using Module = HMODULE;
static void *symbol(Module m, const char *name) { return reinterpret_cast<void *>(GetProcAddress(m, name)); }
#else
#include <dlfcn.h>
using Module = void *;
static void *symbol(Module m, const char *name) { return dlsym(m, name); }
#endif

namespace cbd {

UcLib UC;

template <typename T>
static bool get(Module m, const char *name, T &slot, char *err, size_t errlen) {
    slot = reinterpret_cast<T>(symbol(m, name));
    if (!slot)
        snprintf(err, errlen, "no %s in the Unicorn library", name);
    return slot != nullptr;
}

bool load_unicorn(const wchar_t *dll, char *err, size_t errlen) {
#ifdef _WIN32
    Module u = LoadLibraryW(dll);
    if (!u) {
        snprintf(err, errlen, "cannot load unicorn.dll (error %lu)", GetLastError());
        return false;
    }
#else
    Module u = dlopen(utf8(dll).c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!u) {
        const char *why = dlerror();
        snprintf(err, errlen, "cannot load the Unicorn library (%s)", why ? why : "dlopen failed");
        return false;
    }
#endif
    return get(u, "uc_open", UC.open, err, errlen) && get(u, "uc_close", UC.close, err, errlen) &&
           get(u, "uc_reg_read", UC.reg_read, err, errlen) && get(u, "uc_reg_write", UC.reg_write, err, errlen) &&
           get(u, "uc_mem_read", UC.mem_read, err, errlen) && get(u, "uc_mem_write", UC.mem_write, err, errlen) &&
           get(u, "uc_ctl", UC.ctl, err, errlen) &&
           get(u, "uc_mem_map", UC.mem_map, err, errlen) && get(u, "uc_mem_map_ptr", UC.mem_map_ptr, err, errlen) &&
           get(u, "uc_emu_start", UC.emu_start, err, errlen) && get(u, "uc_emu_stop", UC.emu_stop, err, errlen) &&
           get(u, "uc_hook_add", UC.hook_add, err, errlen) && get(u, "uc_strerror", UC.strerror, err, errlen) &&
           get(u, "uc_context_alloc", UC.context_alloc, err, errlen) && get(u, "uc_context_save", UC.context_save, err, errlen) &&
           get(u, "uc_context_restore", UC.context_restore, err, errlen);
}

}  // namespace cbd
