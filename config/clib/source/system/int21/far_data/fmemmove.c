/* _fmemmove: memmove for far pointers, in every memory model */
#define memmove _fmemmove
#define _lib_move _lib_far_move
#include "../../../memory/memmove.c"
