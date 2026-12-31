/* is_wctype: the older name of iswctype */
#include <ctype.h>

int __cdecl is_wctype(wint_t c, wctype_t kinds) { return _isctype(c, kinds); }
