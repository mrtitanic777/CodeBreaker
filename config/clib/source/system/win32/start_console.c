/* mainCRTStartup: the start of a program with main */
#include <stdlib.h>
#include "win32.h"

int __cdecl main(int, char **, char **);

void __cdecl mainCRTStartup(void) {
    _lib_begin();
    exit(main(__argc, __argv, _environ));
}
