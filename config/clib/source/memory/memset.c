/* memset: a block filled */
#include <string.h>

#ifdef _MSC_VER
#pragma function(memset)
#endif

void *__cdecl memset(void *to, int value, size_t count) {
#if defined(_M_IX86)
    __asm {
        mov edi, to
        movzx eax, byte ptr value
        imul eax, eax, 01010101h
        mov edx, count
        mov ecx, edx
        shr ecx, 2
        rep stosd
        mov ecx, edx
        and ecx, 3
        rep stosb
    }
#else
    char *t = to;
    while (count-- > 0) *t++ = (char)value;
#endif
    return to;
}
