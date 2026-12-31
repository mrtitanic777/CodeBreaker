/* _lib_variable _lib_set_variable _putenv: the environment's entries */
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include "variables.h"

#ifdef WIDE_TEXT
#include <wchar.h>
#define LIST _wenviron
#define UPPER(c) towupper(c)
#else
#define LIST _environ
#define UPPER(c) toupper((unsigned char)(c))
#endif

/* (a small and a large letter are the same) */
int __cdecl LIB(variable)(const character *name, size_t length) {
    int i;
#ifdef WIDE_TEXT
    if (LIST == 0) _lib_both_environments();
#elif !defined(_LIB_16)
    if (LIST == 0 && _lib_make_environment != 0) _lib_make_environment();
#endif
    for (i = 0; LIST[i] != 0; ++i) {
        const character *entry = LIST[i];
        size_t n = 0;
        while (n < length && entry[n] != 0 && UPPER(entry[n]) == UPPER(name[n])) ++n;
        if (n == length && entry[n] == '=') break;
    }
    return i;
}

/* The entries this function made; those that the program began with, and its own array, are not ours to give back. */
static character **made;
static int room;

int __cdecl LIB(set_variable)(const character *text, const character *is) {
    character *entry;
    int count = 0, at = LIB(variable)(text, is - text);
    while (LIST[count] != 0) ++count;
    if (is[1] == 0) {
        for (; at < count; ++at) LIST[at] = LIST[at + 1];
        return 1;
    }
    entry = _sys_allocate((STR(len)(text) + 1) * sizeof(character), 0);
    if (entry == 0) return 0;
    STR(cpy)(entry, text);
    if (at == count) {
        if (LIST != made || count + 1 >= room) {
            character **larger = _sys_allocate((count + 32) * sizeof(character *), 0);
            if (larger == 0) {
                _sys_release(entry);
                return 0;
            }
            memcpy(larger, LIST, count * sizeof(character *));
            if (made != 0) _sys_release(made);
            LIST = made = larger;
            room = count + 32;
        }
        LIST[count + 1] = 0;
    }
    LIST[at] = entry;                           /* (the old text stays: getenv may have given it away) */
    return 1;
}

/* "NAME=value"; "NAME=" takes it away. */
int __cdecl NAMED(_putenv, _wputenv)(const character *text) {
    const character *is = STR(chr)(text, '=');
    if (is == 0 || is == text || !LIB(set_variable)(text, is)) return -1;
#ifndef _LIB_16
    if (NAMED(_lib_tell_wide, _lib_tell_narrow) != 0) NAMED(_lib_tell_wide, _lib_tell_narrow)(text);
#endif
    return SYS(set_variable)(text, is - text, is + 1) == 0 ? 0 : -1;
}
