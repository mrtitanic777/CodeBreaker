/* realloc: a block of another size */
#include <malloc.h>
#include "../library.h"

void *__cdecl realloc(void *block, size_t size) {
    if (block == 0) return _sys_allocate(size == 0 ? 1 : size, 0);
    if (size == 0) {
        _sys_release(block);
        return 0;
    }
    return _sys_resize(block, size, 0);
}
