/* whole.h -- whole numbers from texts. */
#ifndef WHOLE_H
#define WHOLE_H

#include "../character.h"

#ifdef WIDE_TEXT                        /* (wide/wide_whole.c) */
#define _lib_whole _lib_wide_whole
#define _lib_whole_of _lib_wide_whole_of
#endif

/* As atol: digits of base 10, and nothing is said of a number that is too large. */
long __cdecl _lib_whole(const character *text);
/* As strtol, or strtoul when not `is_signed`. */
unsigned long __cdecl _lib_whole_of(const character *text, character **end, int base, int is_signed);

#endif
