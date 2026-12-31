/* _lib_environment _environ: the environment as main has it */
#include <stdlib.h>
#include <string.h>
#include "../library.h"

char **_LIB_NEAR _environ = 0;

/* (Windows keeps the folders of the drives there, as "=C:=C:\...": no variables of a program) */
void __cdecl _lib_environment(void) {
    const size_t size = _sys_environment(0, 0);
    char *all = _sys_allocate(size, 0), *at;
    size_t count = 0;
    if (all == 0) _amsg_exit(9);
    _sys_environment(all, size);
    for (at = all; *at != 0; at += strlen(at) + 1) count += *at != '=';
    _environ = _sys_allocate((count + 1) * sizeof(char *), 0);
    if (_environ == 0) _amsg_exit(9);
    count = 0;
    for (at = all; *at != 0; at += strlen(at) + 1) {
        if (*at == '=') continue;
        _environ[count] = _sys_allocate(strlen(at) + 1, 0);
        if (_environ[count] == 0) _amsg_exit(9);
        strcpy(_environ[count++], at);
    }
    _environ[count] = 0;
    _sys_release(all);
}
