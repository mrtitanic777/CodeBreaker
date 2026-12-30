/* __iscsym: may it be in a name of C */
#include <ctype.h>

int __cdecl __iscsym(int c) { return _isctype(c, _UPPER | _LOWER | _DIGIT) || c == '_'; }
