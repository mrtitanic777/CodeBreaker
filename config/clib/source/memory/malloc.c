/* malloc: a block from the heap */
#include <malloc.h>
#include "../library.h"

/* (errno stays as it is when there is no memory, as with Microsoft's) */
void *__cdecl malloc(size_t size) { return _sys_allocate(size == 0 ? 1 : size, 0); }
