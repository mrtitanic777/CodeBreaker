/* whole.h -- whole numbers from texts. */
#ifndef WHOLE_H
#define WHOLE_H

/* What a text is made of, and the number of a character without its sign. The wide library has the same functions for wide characters (wide/wide_whole.c). */
#ifdef WIDE_TEXT
#include <stddef.h>
typedef wchar_t letter;
#define CODE(c) (c)
#define _lib_whole _lib_wide_whole
#define _lib_whole_of _lib_wide_whole_of
#else
typedef char letter;
#define CODE(c) ((unsigned char)(c))
#endif

/* As atol: digits of base 10, and nothing is said of a number that is too large. */
long __cdecl _lib_whole(const letter *text);
/* As strtol, or strtoul when not `is_signed`. */
unsigned long __cdecl _lib_whole_of(const letter *text, letter **end, int base, int is_signed);

#endif
