/* _stricmp _strcmpi _strnicmp _strlwr _strupr stricmp strcmpi strnicmp strlwr strupr: small and large letters */
#include <ctype.h>
#include <string.h>

int __cdecl _strnicmp(const char *a, const char *b, size_t count) {
    for (; count > 0; --count, ++a, ++b) {
        const int x = tolower((unsigned char)*a), y = tolower((unsigned char)*b);
        if (x != y) return x < y ? -1 : 1;
        if (x == 0) break;
    }
    return 0;
}

int __cdecl _stricmp(const char *a, const char *b) {
    for (;; ++a, ++b) {
        const int x = tolower((unsigned char)*a), y = tolower((unsigned char)*b);
        if (x != y) return x < y ? -1 : 1;
        if (x == 0) return 0;
    }
}

char *__cdecl _strlwr(char *text) {
    char *t = text;
    for (; *t != 0; ++t) *t = (char)tolower((unsigned char)*t);
    return text;
}

char *__cdecl _strupr(char *text) {
    char *t = text;
    for (; *t != 0; ++t) *t = (char)toupper((unsigned char)*t);
    return text;
}

int __cdecl _strcmpi(const char *a, const char *b) { return _stricmp(a, b); }
int __cdecl stricmp(const char *a, const char *b) { return _stricmp(a, b); }
int __cdecl strcmpi(const char *a, const char *b) { return _stricmp(a, b); }
int __cdecl strnicmp(const char *a, const char *b, size_t count) { return _strnicmp(a, b, count); }
char *__cdecl strlwr(char *text) { return _strlwr(text); }
char *__cdecl strupr(char *text) { return _strupr(text); }
