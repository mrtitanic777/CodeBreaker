/* _mbstrlen: the characters of a text, by the country of setlocale */
#include <stdlib.h>
#include <string.h>

/* (that is always "C", where each has one byte: see mblen) */
size_t __cdecl _mbstrlen(const char *text) { return strlen(text); }
