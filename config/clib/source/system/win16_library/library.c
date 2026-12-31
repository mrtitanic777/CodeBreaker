/* _win16_start _win16_library_end: what a library does before LibMain and after _WEP */
#include <stdlib.h>
#include "../win16/win16.h"

void __cdecl _cinit(void);
void __cdecl _lib_environment(void);

/* (a library has no arguments: the command line is that of the program, and LibMain gets it) */
void __far __cdecl _win16_start(void) {
    _sys_begin();
    _lib_environment();
    _cinit();
}

void __far __cdecl _win16_library_end(void) { _cexit(); }
