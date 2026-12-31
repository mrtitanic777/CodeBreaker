/* _sys_run _sys_start _sys_program_type _sys_is_searched: Windows waits for no program that another one starts, so there is none to run */
#include "win16.h"

int __cdecl _sys_run(const char *command, int *code) {
    (void)command;
    (void)code;
    return 2;
}

int __cdecl _sys_start(const char *path, const char *const *words, const char *const *variables, int how, int *result) {
    (void)path;
    (void)words;
    (void)variables;
    (void)how;
    (void)result;
    return 1;
}
const char *__cdecl _sys_program_type(int i) { return i == 0 ? ".exe" : 0; }
int __cdecl _sys_is_searched(const char *name) {
    (void)name;
    return 0;
}
