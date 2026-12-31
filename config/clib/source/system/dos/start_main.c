/* _dos_start: the start of a program with main */
#include <stdlib.h>
#include "../../library.h"

int __cdecl main(int, char **, char **);

void __far __cdecl _dos_start(void) {
    _lib_begin();
    exit(main(__argc, __argv, _environ));
}
