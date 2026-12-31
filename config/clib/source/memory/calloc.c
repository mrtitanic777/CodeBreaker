/* calloc: a block of zeros from the heap */
#include <malloc.h>
#include "../library.h"

void *__cdecl calloc(size_t count, size_t size) {
    if (size != 0 && count > (size_t)-1 / size) return 0;
    size *= count;
    return _sys_allocate(size == 0 ? 1 : size, 1);
}
