/* character.h -- what a text is made of. Some sources are compiled twice: a source in wide/ defines WIDE_TEXT and takes in the narrow one, whose
   functions then have the names of the wide ones. */
#ifndef CHARACTER_H
#define CHARACTER_H

#ifdef WIDE_TEXT
#include <stddef.h>
typedef wchar_t character;
#define CODE(c) (c)                     /* its number, without a sign */
#define TEXT(t) L##t
#define NAMED(narrow, wide) wide        /* the one or the other name */
#define SYS(name) _sys_wide_##name      /* ... of a function of system.h, of one of the library's own, of one of string.h */
#define LIB(name) _lib_wide_##name
#define STR(name) wcs##name
#else
typedef char character;
#define CODE(c) ((unsigned char)(c))
#define TEXT(t) t
#define NAMED(narrow, wide) narrow
#define SYS(name) _sys_##name
#define LIB(name) _lib_##name
#define STR(name) str##name
#endif

#endif
