/* _mbschr _mbsrchr _mbsstr _mbsspn _mbscspn _mbsspnp _mbspbrk: looking for something in a text */
#include <string.h>
#include "multibyte.h"

byte *__cdecl _mbschr(const byte *in, unsigned c) {
    int width;
    c = CODE_OF(c);
    if (c == 0) return (byte *)in + strlen((const char *)in);
    for (; (width = _lib_width(in)) != 0; in += width)
        if (_lib_character(in) == c) return (byte *)in;
    return 0;
}

byte *__cdecl _mbsrchr(const byte *in, unsigned c) {
    const byte *found = 0;
    int width;
    c = CODE_OF(c);
    if (c == 0) return (byte *)in + strlen((const char *)in);
    for (; (width = _lib_width(in)) != 0; in += width)
        if (_lib_character(in) == c) found = in;
    return (byte *)found;
}

byte *__cdecl _mbsstr(const byte *in, const byte *what) {
    const size_t length = _lib_bytes(what);
    int width;
    if (length == 0) return (byte *)in;
    for (; (width = _lib_width(in)) != 0; in += width)
        if (strncmp((const char *)in, (const char *)what, length) == 0) return (byte *)in;
    return 0;
}

/* The bytes up to the first character that is among `any`, or that is not. */
static size_t bytes_until(const byte *in, const byte *any, int is_wanted) {
    size_t at = 0;
    int width;
    while ((width = _lib_width(in + at)) != 0 && _lib_is_among(_lib_character(in + at), any) != is_wanted) at += width;
    return at;
}

size_t __cdecl _mbsspn(const byte *in, const byte *any) { return bytes_until(in, any, 0); }
size_t __cdecl _mbscspn(const byte *in, const byte *any) { return bytes_until(in, any, 1); }

byte *__cdecl _mbsspnp(const byte *in, const byte *any) {
    in += bytes_until(in, any, 0);
    return _lib_width(in) != 0 ? (byte *)in : 0;
}

byte *__cdecl _mbspbrk(const byte *in, const byte *any) {
    in += bytes_until(in, any, 1);
    return _lib_width(in) != 0 ? (byte *)in : 0;
}
