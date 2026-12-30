/* memmove: a block copied, also over a part of itself */
#include <string.h>
#include "../library.h"

void *__cdecl memmove(void *to, const void *from, size_t count) { return _lib_move(to, from, count); }
