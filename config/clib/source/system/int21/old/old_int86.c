/* int86: the older name of _int86 */
#include <dos.h>

int __cdecl int86(int number, union _REGS *in, union _REGS *out) { return _int86(number, in, out); }
