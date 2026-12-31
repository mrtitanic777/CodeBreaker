/* intdosx: the older name of _intdosx */
#include <dos.h>

int __cdecl intdosx(union _REGS *in, union _REGS *out, struct _SREGS *segments) { return _intdosx(in, out, segments); }
