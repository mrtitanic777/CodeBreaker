/* atexit: a function to be called at the end of the program */
#include <stdlib.h>
#include "../library.h"

int __cdecl atexit(void (__cdecl *f)(void)) { return _lib_at_end(f, 0) ? 0 : -1; }
