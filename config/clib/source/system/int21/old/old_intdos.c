/* intdos: the older name of _intdos */
#include <dos.h>

int __cdecl intdos(union _REGS *in, union _REGS *out) { return _intdos(in, out); }
