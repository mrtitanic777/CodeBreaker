/* _ismbcalnum _ismbcalpha _ismbcdigit _ismbcgraph _ismbclegal _ismbclower _ismbcprint _ismbcpunct _ismbcspace _ismbcupper _mbctolower _mbctoupper _lib_folded: what a character is, and its small and large letter */
#include <ctype.h>
#include "multibyte.h"

/* Is a character of two bytes of these kinds. */
static int is_of(unsigned c, unsigned kinds) { return _lib_page_country != 0 && (_sys_kinds(_lib_page_country, c) & kinds) != 0; }

int __cdecl _ismbcalnum(unsigned c) { return c > 255 ? is_of(c, _ALPHA | _DIGIT) : _ismbbalnum(c); }
int __cdecl _ismbcalpha(unsigned c) { return c > 255 ? is_of(c, _ALPHA) : _ismbbalpha(c); }
int __cdecl _ismbcdigit(unsigned c) { return c > 255 ? is_of(c, _DIGIT) : isdigit(c); }
int __cdecl _ismbcgraph(unsigned c) { return c > 255 ? is_of(c, _ALPHA | _DIGIT | _PUNCT) : _ismbbgraph(c); }
int __cdecl _ismbcprint(unsigned c) { return c > 255 ? is_of(c, _ALPHA | _DIGIT | _PUNCT | _SPACE | _BLANK) : _ismbbprint(c); }
int __cdecl _ismbcpunct(unsigned c) { return c > 255 ? is_of(c, _PUNCT) : _ismbbpunct(c); }
int __cdecl _ismbcspace(unsigned c) { return c > 255 ? is_of(c, _SPACE) : isspace(c); }
int __cdecl _ismbclower(unsigned c) { return c > 255 ? is_of(c, _LOWER) : islower(c) != 0; }
int __cdecl _ismbcupper(unsigned c) { return c > 255 ? is_of(c, _UPPER) : isupper(c) != 0; }
int __cdecl _ismbclegal(unsigned c) { return c <= 0xFFFF && _ismbblead(c >> 8) && _ismbbtrail(c); }

unsigned __cdecl _mbctolower(unsigned c) {
    if (c <= 255) return isupper(c) ? c - 'A' + 'a' : c;
    return _lib_page_country != 0 && _ismbblead(c >> 8) ? _sys_letter(_lib_page_country, c, 0) : c;
}

unsigned __cdecl _mbctoupper(unsigned c) {
    if (c <= 255) return islower(c) ? c - 'a' + 'A' : c;
    return _lib_page_country != 0 && _ismbblead(c >> 8) ? _sys_letter(_lib_page_country, c, 1) : c;
}

unsigned __cdecl _lib_folded(unsigned c) { return _mbctolower(c); }
