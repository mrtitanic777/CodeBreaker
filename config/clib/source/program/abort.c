/* abort: the end of a program that cannot go on */
#include <stdlib.h>
#include "../signals/signals.h"

void __cdecl abort(void) {
    _sys_say("\r\nabnormal program termination\r\n");
    _lib_raise(SIGABRT);
    _exit(3);
}
