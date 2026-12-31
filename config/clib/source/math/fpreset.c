/* _fpreset: the processor for numbers as at the beginning of a program */
#include <float.h>

/* To the nearest, and no error stops the program; with 53 bits, in 16 bits with all 64. */
#ifdef _LIB_16
static const unsigned begin = 0x133f;
#else
static const unsigned short begin = 0x27f;
#endif

void __cdecl _fpreset(void) {
    __asm fninit
    __asm fldcw begin
}
