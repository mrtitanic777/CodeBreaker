/* isalnum: is it a letter or digit */
#include <ctype.h>

int __cdecl isalnum(int c) { return _isctype(c, _UPPER | _LOWER | _DIGIT); }
