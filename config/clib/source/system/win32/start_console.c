/* mainCRTStartup: the start of a program with main */
#include <stdlib.h>
#include "win32.h"

int __cdecl NAMED(main, wmain)(int, character **, character **);

void __cdecl NAMED(mainCRTStartup, wmainCRTStartup)(void) {
    LIB(begin)();
    exit(NAMED(main(__argc, __argv, _environ), wmain(__argc, __wargv, _wenviron)));
}
