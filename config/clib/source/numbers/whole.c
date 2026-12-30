/* _lib_whole _lib_whole_of: whole numbers from texts */
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include "whole.h"

long __cdecl _lib_whole(const char *text) {
    unsigned long number = 0;
    int is_negative = 0;
    while (_isctype((unsigned char)*text, _SPACE)) ++text;
    if (*text == '-' || *text == '+') is_negative = *text++ == '-';
    for (; (unsigned)*text - '0' < 10; ++text) number = number * 10 + (*text - '0');
    return (long)(is_negative ? 0 - number : number);
}

static unsigned digit_of(char c) {
    return _isctype((unsigned char)c, _DIGIT) ? c - '0' : _isctype((unsigned char)c, _UPPER) ? c - 'A' + 10u : _isctype((unsigned char)c, _LOWER) ? c - 'a' + 10u : 99u;
}

unsigned long __cdecl _lib_whole_of(const char *text, char **end, int base, int is_signed) {
    const char *at = text;
    unsigned long number = 0, most;
    int is_negative = 0, any = 0, is_too_large = 0;
    if (end != 0) *end = (char *)text;
    if (base < 0 || base == 1 || base > 36) return 0;
    while (_isctype((unsigned char)*at, _SPACE)) ++at;
    if (*at == '-' || *at == '+') is_negative = *at++ == '-';
    if (base == 0) base = *at != '0' ? 10 : at[1] == 'x' || at[1] == 'X' ? 16 : 8;
    if (base == 16 && *at == '0' && (at[1] == 'x' || at[1] == 'X') && digit_of(at[2]) < 16) at += 2;
    for (;; ++at) {
        const unsigned digit = digit_of(*at);
        if (digit >= (unsigned)base) break;
        any = 1;
        if (number > (ULONG_MAX - digit) / base) is_too_large = 1;
        else number = number * base + digit;
    }
    if (!any) return 0;
    if (end != 0) *end = (char *)at;
    most = !is_signed ? ULONG_MAX : is_negative ? (unsigned long)LONG_MAX + 1 : LONG_MAX;
    if (is_too_large || number > most) {
        errno = ERANGE;
        return most;
    }
    return is_negative ? 0 - number : number;
}
