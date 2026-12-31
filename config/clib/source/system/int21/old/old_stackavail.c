/* stackavail: the older name of _stackavail */
#include <malloc.h>

size_t __cdecl stackavail(void) { return _stackavail(); }
