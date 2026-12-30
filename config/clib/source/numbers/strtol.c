/* strtol: a whole number of any base from a text */
#include <stdlib.h>
#include "whole.h"

long __cdecl strtol(const char *text, char **end, int base) { return (long)_lib_whole_of(text, end, base, 1); }
