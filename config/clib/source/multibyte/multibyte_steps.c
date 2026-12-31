/* _lib_width _lib_character _lib_bytes _lib_first_bytes _lib_whole_bytes _lib_is_among _mbclen _mbsinc _mbsnextc _mbsninc _mbsnbcnt _mbsnccnt _mbslen _mbsdec _mbccpy _mbsbtype _mbbtype _ismbslead _ismbstrail: from character to character */
#include "multibyte.h"

int __cdecl _lib_width(const byte *t) {
    if (t[0] == 0) return 0;
    if (!_ismbblead(t[0])) return 1;
    return t[1] != 0 ? 2 : 0;
}

unsigned __cdecl _lib_character(const byte *t) {
    const int width = _lib_width(t);
    return width == 0 ? 0 : width == 1 ? t[0] : t[0] << 8 | t[1];
}

size_t __cdecl _lib_whole_bytes(const byte *t, size_t bytes) {
    size_t at = 0;
    while (at < bytes) {
        const size_t width = _lib_width(t + at);
        if (width == 0 || width > bytes - at) break;
        at += width;
    }
    return at;
}

size_t __cdecl _lib_bytes(const byte *t) { return _lib_whole_bytes(t, (size_t)-1); }

size_t __cdecl _lib_first_bytes(const byte *t, size_t characters) {
    size_t at = 0;
    for (; characters > 0; --characters) {
        const int width = _lib_width(t + at);
        if (width == 0) break;
        at += width;
    }
    return at;
}

int __cdecl _lib_is_among(unsigned c, const byte *any) {
    int width;
    for (; (width = _lib_width(any)) != 0; any += width)
        if (_lib_character(any) == c) return 1;
    return 0;
}

/* (it may be asked before the second byte is there: that is not looked at) */
size_t __cdecl _mbclen(const byte *t) { return _ismbblead(t[0]) ? 2 : 1; }

byte *__cdecl _mbsinc(const byte *t) { return (byte *)t + (_lib_width(t) == 2 ? 2 : 1); }

unsigned __cdecl _mbsnextc(const byte *t) { return _ismbblead(t[0]) ? t[0] << 8 | t[1] : t[0]; }

size_t __cdecl _mbsnbcnt(const byte *t, size_t characters) { return _lib_first_bytes(t, characters); }

byte *__cdecl _mbsninc(const byte *t, size_t characters) { return t == 0 ? 0 : (byte *)t + _lib_first_bytes(t, characters); }

size_t __cdecl _mbsnccnt(const byte *t, size_t bytes) {
    const byte *const end = t + _lib_whole_bytes(t, bytes);
    size_t count = 0;
    for (; t < end; ++count) t += _lib_width(t);
    return count;
}

size_t __cdecl _mbslen(const byte *t) { return _mbsnccnt(t, (size_t)-1); }

/* The character before the one at `at`, which begins a character or is the end. */
byte *__cdecl _mbsdec(const byte *start, const byte *at) {
    const byte *t = at - 1;
    if (at <= start) return 0;
    if (_ismbblead(*t)) return (byte *)(t > start ? t - 1 : start);     /* (as a second byte, then) */
    /* As many first bytes as stand before this one, two make a character; is one left over, this byte is its second. */
    while (t > start && _ismbblead(t[-1])) --t;
    return (byte *)at - 1 - ((at - 1 - t) & 1);
}

void __cdecl _mbccpy(byte *to, const byte *from) {
    to[0] = from[0];
    if (_ismbblead(from[0])) to[1] = from[1];
}

/* What `c` is behind a byte of the kind `before`. */
int __cdecl _mbbtype(byte c, int before) {
    if (before == _MBC_LEAD) return _ismbbtrail(c) ? _MBC_TRAIL : _MBC_ILLEGAL;
    if (_ismbblead(c)) return _MBC_LEAD;
    return _ismbbprint(c) ? _MBC_SINGLE : _MBC_ILLEGAL;
}

int __cdecl _mbsbtype(const byte *t, size_t at) {
    int kind = _MBC_ILLEGAL;
    if (_getmbcp() == 0) return _MBC_SINGLE;
    for (;; ++t) {
        if (*t == 0) return _MBC_ILLEGAL;
        kind = _mbbtype(*t, kind);
        if (at-- == 0) return kind;
    }
}

/* Whether the byte at `at` is the first or the second of two. */
static int is_part(const byte *t, const byte *at, int is_second) {
    for (; t <= at && *t != 0; ++t) {
        if (!_ismbblead(*t)) continue;
        if (t == at) return is_second ? 0 : -1;
        if (++t == at) return is_second && *t != 0 ? -1 : 0;
        if (*t == 0) break;
    }
    return 0;
}
int __cdecl _ismbslead(const byte *start, const byte *at) { return is_part(start, at, 0); }
int __cdecl _ismbstrail(const byte *start, const byte *at) { return is_part(start, at, 1); }
