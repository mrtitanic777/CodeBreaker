/* _wgetenv: a variable of the environment */
#include <stdlib.h>
#include <wchar.h>
#include "../../program/variables.h"

wchar_t *__cdecl _wgetenv(const wchar_t *name) {
    const size_t length = wcslen(name);
    const int at = _lib_wide_variable(name, length);
    const wchar_t *const entry = length == 0 ? 0 : _wenviron[at];
    return entry == 0 ? 0 : (wchar_t *)entry + length + 1;
}
