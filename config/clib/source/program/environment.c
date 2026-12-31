/* _lib_environment _environ: the environment as main has it */
#include <stdlib.h>
#include <string.h>
#include "../character.h"
#include "../library.h"

character **_LIB_NEAR NAMED(_environ, _wenviron) = 0;

/* (Windows keeps the folders of the drives there, as "=C:=C:\...": no variables of a program) */
void __cdecl LIB(environment)(void) {
    const size_t size = SYS(environment)(0, 0);
    character *all = _sys_allocate(size * sizeof(character), 0), *at;
    character **list;
    size_t count = 0;
    if (all == 0) _amsg_exit(9);
    SYS(environment)(all, size);
    for (at = all; *at != 0; at += STR(len)(at) + 1) count += *at != '=';
    list = _sys_allocate((count + 1) * sizeof(character *), 0);
    if (list == 0) _amsg_exit(9);
    count = 0;
    for (at = all; *at != 0; at += STR(len)(at) + 1) {
        if (*at == '=') continue;
        list[count] = _sys_allocate((STR(len)(at) + 1) * sizeof(character), 0);
        if (list[count] == 0) _amsg_exit(9);
        STR(cpy)(list[count++], at);
    }
    list[count] = 0;
    NAMED(_environ, _wenviron) = list;
    _sys_release(all);
}
