/* int86x: the older name of _int86x */
#include <dos.h>

int __cdecl int86x(int number, union _REGS *in, union _REGS *out, struct _SREGS *segments) { return _int86x(number, in, out, segments); }
