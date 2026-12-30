/* memcpy memmove memset memcmp memchr _memicmp memicmp _memccpy memccpy: blocks of bytes */
#include <ctype.h>
#include <string.h>

#ifdef _MSC_VER
#pragma function(memcpy, memset, memcmp)
#endif

/* Which of the two begins first is asked by way of the distance, which any C allows only within one block; where the
   blocks lie apart either order is right. */
void *__cdecl memmove(void *to, const void *from, size_t count) {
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

/* (programs that copied blocks over themselves worked with other libraries, so here too) */
void *__cdecl memcpy(void *to, const void *from, size_t count) { return memmove(to, from, count); }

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

int __cdecl memcmp(const void *a, const void *b, size_t count) {
    const unsigned char *x = a, *y = b;
    for (; count > 0; --count, ++x, ++y)
        if (*x != *y) return *x < *y ? -1 : 1;
    return 0;
}

void *__cdecl memchr(const void *in, int byte, size_t count) {
    const unsigned char *p = in;
    for (; count > 0; --count, ++p)
        if (*p == (unsigned char)byte) return (void *)p;
    return 0;
}

int __cdecl _memicmp(const void *a, const void *b, unsigned int count) {
    const unsigned char *x = a, *y = b;
    for (; count > 0; --count, ++x, ++y) {
        const int difference = tolower(*x) - tolower(*y);
        if (difference != 0) return difference;
    }
    return 0;
}

void *__cdecl _memccpy(void *to, const void *from, int last, unsigned int count) {
    char *t = to;
    const char *f = from;
    while (count-- > 0)
        if ((*t++ = *f++) == (char)last) return t;
    return 0;
}

int __cdecl memicmp(const void *a, const void *b, unsigned int count) { return _memicmp(a, b, count); }
void *__cdecl memccpy(void *to, const void *from, int last, unsigned int count) { return _memccpy(to, from, last, count); }
