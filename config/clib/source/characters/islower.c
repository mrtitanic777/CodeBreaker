/* islower: is it a small letter */
#include <ctype.h>

int __cdecl islower(int c) { return _isctype(c, _LOWER); }
