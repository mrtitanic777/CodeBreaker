/* _fpreset: the processor for numbers as at the beginning of a program */
#include <float.h>
#include "../library.h"

void __cdecl _fpreset(void) { _sys_reset_floating(); }
