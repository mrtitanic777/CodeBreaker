/* free: a block given back */
#include <malloc.h>
#include "../library.h"

void __cdecl free(void *block) {
    if (block != 0) _sys_release(block);
}
