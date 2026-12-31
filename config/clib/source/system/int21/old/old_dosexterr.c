/* dosexterr: the older name of _dosexterr */
#include <dos.h>

int __cdecl dosexterr(struct _DOSERROR *error) { return _dosexterr(error); }
