/* _lib_begin: what comes before main */
#include "../library.h"

void __cdecl _cinit(void);
void __cdecl _lib_arguments(void);
void __cdecl _lib_environment(void);

void __cdecl _lib_begin(void) {
    _sys_begin();
    _lib_arguments();
    _lib_environment();
    _cinit();
}
