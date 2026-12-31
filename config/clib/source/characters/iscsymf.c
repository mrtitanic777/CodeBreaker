/* __iscsymf: may it begin a name of C */
#include <ctype.h>

int __cdecl __iscsymf(int c) { return _isctype(c, _UPPER | _LOWER) || c == '_'; }
