/* memcpy: a block copied */
#include <string.h>
#include "../library.h"

#ifdef _MSC_VER
#pragma function(memcpy)
#endif

/* (programs that copied blocks over themselves worked with other libraries, so here too) */
void *__cdecl memcpy(void *to, const void *from, size_t count) { return _lib_move(to, from, count); }
