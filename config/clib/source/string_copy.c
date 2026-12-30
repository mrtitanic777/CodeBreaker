/* strlen strcpy strncpy strcat strncat: length and copies of texts */
#include <string.h>

#ifdef _MSC_VER
#pragma function(strlen, strcpy, strcat)
#endif

size_t __cdecl strlen(const char *text) {
    const char *end = text;
    while (*end != 0) ++end;
    return (size_t)(end - text);
}

char *__cdecl strcpy(char *to, const char *from) {
    char *t = to;
    while ((*t++ = *from++) != 0) {}
    return to;
}

/* The rest is filled with 0; a longer text has none at its end. */
char *__cdecl strncpy(char *to, const char *from, size_t count) {
    char *t = to;
    for (; count > 0 && *from != 0; --count) *t++ = *from++;
    for (; count > 0; --count) *t++ = 0;
    return to;
}

char *__cdecl strcat(char *to, const char *from) {
    strcpy(to + strlen(to), from);
    return to;
}

char *__cdecl strncat(char *to, const char *from, size_t count) {
    char *t = to + strlen(to);
    for (; count > 0 && *from != 0; --count) *t++ = *from++;
    *t = 0;
    return to;
}
