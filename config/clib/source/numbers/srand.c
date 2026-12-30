/* srand: where the numbers by chance begin */
#include <stdlib.h>
#include "../library.h"

void __cdecl srand(unsigned int first) { _sys_thread()->chance = (unsigned long)first - 1; }
