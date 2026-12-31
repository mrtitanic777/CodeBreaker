/* _lib_move: a block copied, also over a part of itself */
#include "../library.h"

/* Which of the two begins first is asked by way of the distance, which any C allows only within one block; where the
   blocks lie apart either order is right. */
void *__cdecl _lib_move(void *to, const void *from, size_t count) {
#if defined(_M_IX86)
    __asm {
        mov edi, to
        mov esi, from
        mov ecx, count
        mov eax, edi
        sub eax, esi
        cmp eax, ecx                    /* `from` lies below, nearer than `count`: from the end */
        jb backward
        mov edx, ecx
        shr ecx, 2
        rep movsd
        mov ecx, edx
        and ecx, 3
        rep movsb
        jmp done
    backward:
        lea esi, [esi + ecx - 1]
        lea edi, [edi + ecx - 1]
        std
        rep movsb
        cld
    done:
    }
#else
    char *t = to;
    const char *f = from;
    if ((size_t)(t - f) >= count) {
        while (count-- > 0) *t++ = *f++;
    } else {
        while (count-- > 0) t[count] = f[count];
    }
#endif
    return to;
}
