/* _ismbblead _ismbbtrail _ismbbkalnum _ismbbkana _ismbbkprint _ismbbkpunct _ismbbalnum _ismbbalpha _ismbbgraph _ismbbprint _ismbbpunct: what a byte is */
#include <ctype.h>
#include "multibyte.h"

/* (in brackets, for the names are macros, too) */
#define KIND(c) _mbctype[(byte)(c) + 1]
#define IS(c, kinds) _isctype((byte)(c), kinds)
int __cdecl (_ismbblead)(unsigned c) { return (KIND(c) & _M1) != 0; }
int __cdecl (_ismbbtrail)(unsigned c) { return (KIND(c) & _M2) != 0; }
int __cdecl (_ismbbkalnum)(unsigned c) { return (KIND(c) & _MS) != 0; }
int __cdecl (_ismbbkana)(unsigned c) { return (KIND(c) & (_MS | _MP)) != 0; }
int __cdecl (_ismbbkprint)(unsigned c) { return (KIND(c) & (_MS | _MP)) != 0; }
int __cdecl (_ismbbkpunct)(unsigned c) { return (KIND(c) & _MP) != 0; }
int __cdecl _ismbbalnum(unsigned c) { return IS(c, _UPPER | _LOWER | _DIGIT) != 0 || (KIND(c) & _MS) != 0; }
int __cdecl _ismbbalpha(unsigned c) { return IS(c, _UPPER | _LOWER) != 0 || (KIND(c) & _MS) != 0; }
int __cdecl _ismbbgraph(unsigned c) { return IS(c, _UPPER | _LOWER | _DIGIT | _PUNCT) != 0 || (KIND(c) & (_MS | _MP)) != 0; }
int __cdecl _ismbbprint(unsigned c) { return IS(c, _UPPER | _LOWER | _DIGIT | _PUNCT | _BLANK) != 0 || (KIND(c) & (_MS | _MP)) != 0; }
int __cdecl _ismbbpunct(unsigned c) { return IS(c, _PUNCT) != 0 || (KIND(c) & _MP) != 0; }
