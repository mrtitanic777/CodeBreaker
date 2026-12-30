/* _lib_variable _putenv: the environment's entries */
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include "../library.h"
#include "variables.h"

/* (a small and a large letter are the same) */
int __cdecl _lib_variable(const char *name, size_t length) {
    int i;
    for (i = 0; _environ[i] != 0; ++i) {
        const char *entry = _environ[i];
        size_t n = 0;
        while (n < length && entry[n] != 0 && toupper((unsigned char)entry[n]) == toupper((unsigned char)name[n])) ++n;
        if (n == length && entry[n] == '=') break;
    }
    return i;
}

/* The entries this function made; those that the program began with, and its own array, are not ours to give back. */
static char **made;
static int room;

/* "NAME=value"; "NAME=" takes it away. */
int __cdecl _putenv(const char *text) {
    const char *is = strchr(text, '=');
    char *entry;
    int at, count = 0;
    if (is == 0 || is == text) return -1;
    at = _lib_variable(text, is - text);
    while (_environ[count] != 0) ++count;
    if (is[1] == 0) {
        for (; at < count; ++at) _environ[at] = _environ[at + 1];
    } else {
        entry = _sys_allocate(strlen(text) + 1, 0);
        if (entry == 0) return -1;
        strcpy(entry, text);
        if (at == count) {
            if (_environ != made || count + 1 >= room) {
                char **larger = _sys_allocate((count + 32) * sizeof(char *), 0);
                if (larger == 0) {
                    _sys_release(entry);
                    return -1;
                }
                memcpy(larger, _environ, count * sizeof(char *));
                if (made != 0) _sys_release(made);
                _environ = made = larger;
                room = count + 32;
            }
            _environ[count + 1] = 0;
        }
        _environ[at] = entry;                       /* (the old text stays: getenv may have given it away) */
    }
    return _sys_set_variable(text, is - text, is + 1) == 0 ? 0 : -1;
}
