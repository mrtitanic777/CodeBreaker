/* _itow _ltow _ultow: whole numbers as text */
#include <stdlib.h>
#include <wchar.h>

/* As _itoa and its kin, a character at a time. */
static wchar_t *widened(const char *digits, wchar_t *to) {
    wchar_t *t = to;
    while ((*t++ = (unsigned char)*digits++) != 0) {}
    return to;
}

#define MOST_DIGITS 34                  /* 32 of base 2, a sign, the end */

wchar_t *__cdecl _itow(int number, wchar_t *to, int base) {
    char digits[MOST_DIGITS];
    return widened(_itoa(number, digits, base), to);
}

wchar_t *__cdecl _ltow(long number, wchar_t *to, int base) {
    char digits[MOST_DIGITS];
    return widened(_ltoa(number, digits, base), to);
}

wchar_t *__cdecl _ultow(unsigned long number, wchar_t *to, int base) {
    char digits[MOST_DIGITS];
    return widened(_ultoa(number, digits, base), to);
}
