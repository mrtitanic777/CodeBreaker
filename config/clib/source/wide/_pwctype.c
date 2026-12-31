/* _pwctype: the kinds of the first 256 characters, as _pctype */
#include <wchar.h>
#include <ctype.h>

extern unsigned short _ctype[257];

const wctype_t *_pwctype = _ctype + 1;
