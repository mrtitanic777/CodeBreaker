/* isdigit: is it a digit */
#include <ctype.h>

int __cdecl isdigit(int c) { return _isctype(c, _DIGIT); }
