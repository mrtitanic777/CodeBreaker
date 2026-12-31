/* ftime: the older name of _ftime */
#include <sys/timeb.h>

void __cdecl ftime(struct timeb *now) { _ftime((struct _timeb *)now); }
