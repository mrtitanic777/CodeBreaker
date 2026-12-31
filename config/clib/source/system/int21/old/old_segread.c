/* segread: the older name of _segread */
#include <dos.h>

void __cdecl segread(struct _SREGS *segments) { _segread(segments); }
