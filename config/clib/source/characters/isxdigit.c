/* isxdigit: is it a digit of base 16 */
#include <ctype.h>

int __cdecl isxdigit(int c) { return _isctype(c, _HEX); }
