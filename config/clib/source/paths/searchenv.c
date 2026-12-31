/* _searchenv: a file in this folder, or in one of those that a variable lists */
#include <stdlib.h>
#include <string.h>
#include "../library.h"
#include "../program/variables.h"

/* `path` has room for _MAX_PATH characters; "": the file is nowhere. */
void __cdecl _searchenv(const char *name, const char *variable, char *path) {
    ADDRESSED unsigned attributes;
    const size_t length = strlen(variable);
    const char *folders = _environ[_lib_variable(variable, length)];
    if (_sys_attributes(name, &attributes) == 0) {
        if (_fullpath(path, name, _MAX_PATH) == 0) *path = 0;
        return;
    }
    if (folders != 0) {
        ADDRESSED const char *rest;
        rest = folders + length + 1;
        while (_lib_in_folder(&rest, name, path, _MAX_PATH))
            if (*path != 0 && _sys_attributes(path, &attributes) == 0) return;
    }
    *path = 0;
}
