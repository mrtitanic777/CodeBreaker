/* _lib_begin: what comes before main */
#include "../character.h"
#include "../library.h"
#ifdef WIDE_TEXT
#include "variables.h"
#endif

void __cdecl _cinit(void);
void __cdecl LIB(arguments)(void);
void __cdecl LIB(environment)(void);

void __cdecl LIB(begin)(void) {
    _sys_begin();
    LIB(arguments)();
    LIB(environment)();
#ifdef WIDE_TEXT
    _lib_make_environment = _lib_both_environments;
#endif
    _cinit();
}
