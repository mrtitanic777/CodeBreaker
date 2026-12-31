/* hfree: an older name of _hfree */
#include <malloc.h>

void __cdecl hfree(void __huge *block) { _hfree(block); }
