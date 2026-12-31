/* _searchenv: a file in this folder, or in one of those that a variable lists */
#include <stdlib.h>
#include <string.h>
#include "../character.h"
#include "../library.h"
#include "../program/variables.h"

/* `path` has room for _MAX_PATH characters; "": the file is nowhere. */
void __cdecl NAMED(_searchenv, _wsearchenv)(const character *name, const character *variable, character *path) {
    ADDRESSED unsigned attributes;
    const size_t length = STR(len)(variable);
    const int at = LIB(variable)(variable, length);
    const character *folders = NAMED(_environ, _wenviron)[at];
    if (SYS(attributes)(name, &attributes) == 0) {
        if (NAMED(_fullpath, _wfullpath)(path, name, _MAX_PATH) == 0) *path = 0;
        return;
    }
    if (folders != 0) {
        ADDRESSED const character *rest;
        rest = folders + length + 1;
        while (LIB(in_folder)(&rest, name, path, _MAX_PATH))
            if (*path != 0 && SYS(attributes)(path, &attributes) == 0) return;
    }
    *path = 0;
}
