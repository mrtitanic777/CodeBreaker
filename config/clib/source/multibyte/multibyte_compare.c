/* _mbscmp _mbsncmp _mbsnbcmp _mbsicmp _mbsnicmp _mbsnbicmp _mbscoll _mbsncoll _mbsnbcoll _mbsicoll _mbsnicoll _mbsnbicoll: comparing two texts */
#include <string.h>
#include "multibyte.h"

#define ALL ((size_t)-1)

/* By the codes. A character of which `bytes` leaves only half counts as the end. */
static int compare(const byte *a, const byte *b, size_t characters, size_t bytes, int is_any_letter) {
    for (; characters > 0 && bytes > 0; --characters) {
        const size_t width = _lib_width(a);
        unsigned x = width > bytes ? 0 : _lib_character(a), y = (size_t)_lib_width(b) > bytes ? 0 : _lib_character(b);
        if (is_any_letter) {
            x = _lib_folded(x);
            y = _lib_folded(y);
        }
        if (x != y) return x < y ? -1 : 1;
        if (x == 0) break;
        a += width;
        b += _lib_width(b);
        bytes -= width;
    }
    return 0;
}

int __cdecl _mbscmp(const byte *a, const byte *b) { return compare(a, b, ALL, ALL, 0); }
int __cdecl _mbsncmp(const byte *a, const byte *b, size_t characters) { return compare(a, b, characters, ALL, 0); }
int __cdecl _mbsnbcmp(const byte *a, const byte *b, size_t bytes) { return compare(a, b, ALL, bytes, 0); }
int __cdecl _mbsicmp(const byte *a, const byte *b) { return compare(a, b, ALL, ALL, 1); }
int __cdecl _mbsnicmp(const byte *a, const byte *b, size_t characters) { return compare(a, b, characters, ALL, 1); }
int __cdecl _mbsnbicmp(const byte *a, const byte *b, size_t bytes) { return compare(a, b, ALL, bytes, 1); }

/* Where each character has one byte, Windows orders them as its user does, country 0; of the other pages without a country it knows no order. */
#define HAS_ORDER (_lib_page_country != 0 || _getmbcp() == 0)

/* By the order of the page's country. Here half a character is an error, _NLSCMPERROR. */
static int order(const byte *a, const byte *b, size_t bytes, int is_any_letter) {
    size_t a_bytes, b_bytes;
    if (!HAS_ORDER) return compare(a, b, ALL, bytes, is_any_letter);
    a_bytes = strlen((const char *)a);
    b_bytes = strlen((const char *)b);
    if (a_bytes > bytes) a_bytes = bytes;
    if (b_bytes > bytes) b_bytes = bytes;
    return _sys_order(_lib_page_country, a, a_bytes, b, b_bytes, is_any_letter);
}

static int order_characters(const byte *a, const byte *b, size_t characters, int is_any_letter) {
    if (!HAS_ORDER) return compare(a, b, characters, ALL, is_any_letter);
    return _sys_order(_lib_page_country, a, _lib_first_bytes(a, characters), b, _lib_first_bytes(b, characters), is_any_letter);
}

int __cdecl _mbscoll(const byte *a, const byte *b) { return order(a, b, ALL, 0); }
int __cdecl _mbsicoll(const byte *a, const byte *b) { return order(a, b, ALL, 1); }
int __cdecl _mbsnbcoll(const byte *a, const byte *b, size_t bytes) { return order(a, b, bytes, 0); }
int __cdecl _mbsnbicoll(const byte *a, const byte *b, size_t bytes) { return order(a, b, bytes, 1); }
int __cdecl _mbsncoll(const byte *a, const byte *b, size_t characters) { return order_characters(a, b, characters, 0); }
int __cdecl _mbsnicoll(const byte *a, const byte *b, size_t characters) { return order_characters(a, b, characters, 1); }
