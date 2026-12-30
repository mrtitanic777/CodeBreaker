/* atoi: the whole number a text begins with */
#include <stdlib.h>
#include "whole.h"

int __cdecl atoi(const char *text) { return (int)_lib_whole(text); }
