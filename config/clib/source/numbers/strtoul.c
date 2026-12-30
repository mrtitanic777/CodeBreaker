/* strtoul: a whole number without sign of any base from a text */
#include <stdlib.h>
#include "whole.h"

unsigned long __cdecl strtoul(const char *text, char **end, int base) { return _lib_whole_of(text, end, base, 0); }
