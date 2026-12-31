/* _fpreset: the processor for numbers as at the beginning of a program */
#include <float.h>

void __cdecl _fpreset(void) {
    static const unsigned short begin = 0x27f;          /* 53 bits, to the nearest, no error stops the program */
    __asm fninit
    __asm fldcw begin
}
