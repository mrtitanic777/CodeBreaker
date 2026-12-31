/* _sys_run: Windows waits for no program that another one starts, so there is no command to run */
#include "win16.h"

int __cdecl _sys_run(const char *command, int *code) {
    (void)command;
    (void)code;
    return 2;
}
