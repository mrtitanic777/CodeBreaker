/* _lib_both_environments: the environment in narrow and in wide characters */
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "../../program/variables.h"

void __cdecl _lib_environment(void);
void __cdecl _lib_wide_environment(void);

/* (without memory the other list stays as it was, and the variable is only in this one) */
static void __cdecl tell_wide(const char *text) {
    const size_t size = _sys_widen(text, 0, 0);
    wchar_t *const wide = _sys_allocate(size * sizeof(wchar_t), 0);
    const wchar_t *is;
    if (wide == 0) return;
    _sys_widen(text, wide, size);
    is = wcschr(wide, L'=');
    if (is != 0) _lib_wide_set_variable(wide, is);
    _sys_release(wide);
}

static void __cdecl tell_narrow(const wchar_t *text) {
    const size_t size = _sys_narrow(text, 0, 0);
    char *const narrow = _sys_allocate(size, 0);
    const char *is;
    if (narrow == 0) return;
    _sys_narrow(text, narrow, size);
    is = strchr(narrow, '=');
    if (is != 0) _lib_set_variable(narrow, is);
    _sys_release(narrow);
}

void __cdecl _lib_both_environments(void) {
    if (_environ == 0) _lib_environment();
    if (_wenviron == 0) _lib_wide_environment();
    _lib_tell_wide = tell_wide;
    _lib_tell_narrow = tell_narrow;
}
