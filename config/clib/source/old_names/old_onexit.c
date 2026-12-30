/* onexit: the older name of _onexit */
#include <stdlib.h>

_onexit_t __cdecl onexit(_onexit_t f) { return _onexit(f); }
