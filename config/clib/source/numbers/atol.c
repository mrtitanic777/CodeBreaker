/* atol: the whole number a text begins with */
#include <stdlib.h>
#include "whole.h"

long __cdecl atol(const char *text) { return _lib_whole(text); }
