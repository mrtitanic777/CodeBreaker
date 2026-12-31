/* letters.h -- tolower and toupper for the far functions: those of ctype.h are near ones where the program's code is. */
#ifndef LETTERS_H
#define LETTERS_H

#include <ctype.h>

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c; }
static int upper(int c) { return c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c; }
#undef tolower
#undef toupper
#define tolower lower
#define toupper upper

#endif
