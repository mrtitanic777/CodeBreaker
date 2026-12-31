/* _lib_scan_text: values from a text */
#include "format.h"

/* (`from`: where the next character stands) */
static int __cdecl next(void *from) {
    const char **at = from;
    return **at == 0 ? EOF : (unsigned char)*(*at)++;
}
static int __cdecl back(int c, void *from) {
    if (c != EOF) --*(const char **)from;
    return c;
}

int __cdecl _lib_scan_text(const char *text, const char *format, va_list more) {
    ADDRESSED const char *at;
    at = text;
    return _lib_scan_from(next, back, (void *)&at, format, more);
}
