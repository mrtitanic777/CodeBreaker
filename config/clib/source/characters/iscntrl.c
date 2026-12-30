/* iscntrl: is it a control character */
#include <ctype.h>

int __cdecl iscntrl(int c) { return _isctype(c, _CONTROL); }
