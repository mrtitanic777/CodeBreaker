/* raise: interrupts the program itself */
#include "signals.h"

int __cdecl raise(int number) { return _lib_raise(number); }
