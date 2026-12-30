/* isspace: is it a blank or what goes for one */
#include <ctype.h>

int __cdecl isspace(int c) { return _isctype(c, _SPACE); }
