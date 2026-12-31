/* _lib_scan_text: values from a text */
#include "format.h"

/* (`from`: where the next character stands) */
static int __cdecl next(void *from) {
    const character **at = from;
    const character c = **at;
    if (c == 0) return EOF;
    ++*at;
    return CODE(c);
}
static int __cdecl back(int c, void *from) {
    if (c != EOF) --*(const character **)from;
    return c;
}

int __cdecl _lib_scan_text(const character *text, const character *format, va_list more) {
    ADDRESSED const character *at;
    at = text;
    return _lib_scan_from(next, back, (void *)&at, format, more);
}
