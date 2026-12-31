/* getenv: a variable of the environment */
#include <stdlib.h>
#include "../library.h"
#include "variables.h"

char *__cdecl getenv(const char *name) {
    size_t length = 0;
    const char *entry;
    int at;
    while (name[length] != 0) ++length;
    if (length == 0) return 0;
    at = _lib_variable(name, length);
    entry = _environ[at];
    return entry == 0 ? 0 : (char *)entry + length + 1;
}
