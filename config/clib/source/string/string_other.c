/* _strdup _strrev _strset _strnset: a text copied to the heap, turned round, filled */
#include <stdlib.h>
#include <string.h>

char *__cdecl _strdup(const char *text) {
    char *copy;
    if (text == 0) return 0;
    copy = malloc(strlen(text) + 1);
    return copy == 0 ? 0 : strcpy(copy, text);
}

char *__cdecl _strrev(char *text) {
    size_t i = 0, j = strlen(text);
    for (; i + 1 < j; ++i) {
        const char c = text[--j];
        text[j] = text[i];
        text[i] = c;
    }
    return text;
}

char *__cdecl _strset(char *text, int c) {
    char *t = text;
    for (; *t != 0; ++t) *t = (char)c;
    return text;
}

char *__cdecl _strnset(char *text, int c, size_t count) {
    char *t = text;
    for (; count > 0 && *t != 0; --count, ++t) *t = (char)c;
    return text;
}
