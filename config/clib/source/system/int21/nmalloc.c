/* _nmalloc: a block from the near heap, in every memory model */
#include <malloc.h>
#include "blocks.h"

void __near *__cdecl _nmalloc(size_t size) { return _near_allocate(size == 0 ? 1 : size, 0); }
