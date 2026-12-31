/* isleadbyte: is it the first byte of a character of two */
#include <ctype.h>

int __cdecl isleadbyte(int c) { return _isctype((unsigned char)c, _LEADBYTE); }
