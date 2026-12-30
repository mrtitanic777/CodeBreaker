/* isalpha: is it a letter */
#include <ctype.h>

int __cdecl isalpha(int c) { return _isctype(c, _UPPER | _LOWER); }
