/* getenv: a variable of the environment */
#include <stdlib.h>
#include "../library.h"
#include "variables.h"

char *__cdecl getenv(const char *name) {
    size_t length = 0;
    const char *entry;
    while (name[length] != 0) ++length;
    entry = length == 0 ? 0 : _environ[_lib_variable(name, length)];
    return entry == 0 ? 0 : (char *)entry + length + 1;
}
