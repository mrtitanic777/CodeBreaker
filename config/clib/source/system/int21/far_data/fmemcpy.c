/* _fmemcpy: memcpy for far pointers, in every memory model */
#define memcpy _fmemcpy
#define _lib_move _lib_far_move
#include "../../../memory/memcpy.c"
