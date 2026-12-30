/* _lib_begin _osver _winver _winmajor _winminor: what comes before main */
#include <stdlib.h>
#include "../library.h"

void __cdecl _cinit(void);
void __cdecl _lib_arguments(void);
void __cdecl _lib_environment(void);

unsigned int _osver, _winver, _winmajor, _winminor;

void __cdecl _lib_begin(void) {
    _sys_begin();
    _lib_arguments();
    _lib_environment();
    _cinit();
}
