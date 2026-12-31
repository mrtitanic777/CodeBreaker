/* whole.h -- whole numbers from texts. */
#ifndef WHOLE_H
#define WHOLE_H

/* As atol: digits of base 10, and nothing is said of a number that is too large. */
long __cdecl _lib_whole(const char *text);
/* As strtol, or strtoul when not `is_signed`. */
unsigned long __cdecl _lib_whole_of(const char *text, char **end, int base, int is_signed);

#endif
