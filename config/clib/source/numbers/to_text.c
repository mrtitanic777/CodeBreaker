/* _itoa _ltoa _ultoa: whole numbers as text */
#include <stdlib.h>

static char *write(unsigned long number, int is_negative, char *to, unsigned base) {
    char digits[33];
    char *at = to;
    int n = 0;
    do {
        const unsigned digit = (unsigned)(number % base);
        digits[n++] = (char)(digit < 10 ? '0' + digit : 'a' + digit - 10);
    } while ((number /= base) != 0);
    if (is_negative) *at++ = '-';
    while (n > 0) *at++ = digits[--n];
    *at = 0;
    return to;
}

/* A sign only with base 10. */
char *__cdecl _itoa(int number, char *to, int base) {
    if (base == 10 && number < 0) return write(0UL - (unsigned long)(long)number, 1, to, 10);
    return write((unsigned)number, 0, to, base);
}

char *__cdecl _ltoa(long number, char *to, int base) {
    if (base == 10 && number < 0) return write(0UL - (unsigned long)number, 1, to, 10);
    return write(number, 0, to, base);
}

char *__cdecl _ultoa(unsigned long number, char *to, int base) { return write(number, 0, to, base); }
