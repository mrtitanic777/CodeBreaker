/* _mbscpy _mbscat _mbsdup _mbsncpy _mbsnbcpy _mbsncat _mbsnbcat _mbsset _mbsnset _mbsnbset _mbsrev _mbslwr _mbsupr: copying and changing texts */
#include <string.h>
#include "multibyte.h"

#define ALL ((size_t)-1)

byte *__cdecl _mbscpy(byte *to, const byte *from) { return (byte *)strcpy((char *)to, (const char *)from); }
byte *__cdecl _mbscat(byte *to, const byte *from) { return (byte *)strcat((char *)to, (const char *)from); }
byte *__cdecl _mbsdup(const byte *text) { return (byte *)_strdup((const char *)text); }

/* As strncpy: with fewer characters a 0 for each that is missing, and none behind the last if there are that many. */
byte *__cdecl _mbsncpy(byte *to, const byte *from, size_t characters) {
    byte *t = to;
    for (; characters > 0; --characters) {
        const int width = _lib_width(from);
        if (width == 0) break;
        memcpy(t, from, width);
        t += width;
        from += width;
    }
    memset(t, 0, characters);
    return to;
}

/* (no half character: a 0 is in its place) */
byte *__cdecl _mbsnbcpy(byte *to, const byte *from, size_t bytes) {
    const size_t count = _lib_whole_bytes(from, bytes);
    memcpy(to, from, count);
    memset(to + count, 0, bytes - count);
    return to;
}

static byte *append(byte *to, const byte *from, size_t bytes) {
    byte *const end = to + _lib_bytes(to);
    memcpy(end, from, bytes);
    end[bytes] = 0;
    return to;
}
byte *__cdecl _mbsncat(byte *to, const byte *from, size_t characters) { return append(to, from, _lib_first_bytes(from, characters)); }
byte *__cdecl _mbsnbcat(byte *to, const byte *from, size_t bytes) { return append(to, from, _lib_whole_bytes(from, bytes)); }

/* Fills up to `bytes` bytes of the text with `c`; where only one is left for two, with a blank. */
static byte *fill(byte *text, unsigned c, size_t bytes) {
    byte *t = text;
    c = CODE_OF(c);
    while (*t != 0 && bytes > 0) {
        if (c > 255) {
            if (bytes == 1 || t[1] == 0) {
                *t = ' ';
                break;
            }
            *t++ = (byte)(c >> 8);
            --bytes;
        }
        *t++ = (byte)c;
        --bytes;
    }
    return text;
}
byte *__cdecl _mbsset(byte *text, unsigned c) { return fill(text, c, ALL); }
byte *__cdecl _mbsnbset(byte *text, unsigned c, size_t bytes) { return fill(text, c, bytes); }

/* (a second byte whose first is overwritten becomes a blank) */
byte *__cdecl _mbsnset(byte *text, unsigned c, size_t characters) {
    const size_t length = strlen((const char *)text), bytes = CODE_OF(c) > 255 && characters <= ALL / 2 ? characters * 2 : characters;
    const size_t left = bytes < length ? _lib_whole_bytes(text, bytes) : length;
    fill(text, c, bytes);
    if (left < bytes && bytes < length) text[bytes] = ' ';
    return text;
}

/* All bytes from the last to the first, and then those of each character as they were. */
byte *__cdecl _mbsrev(byte *text) {
    byte *t = text, *last = text + _lib_bytes(text);
    int width;
    for (; (width = _lib_width(t)) != 0; t += width)
        if (width == 2) {
            const byte first = t[0];
            t[0] = t[1];
            t[1] = first;
        }
    for (t = text; t < last; ++t) {
        const byte c = *t;
        *t = *--last;
        *last = c;
    }
    return text;
}

static byte *change(byte *text, unsigned (__cdecl *letter)(unsigned)) {
    byte *t = text;
    int width;
    for (; (width = _lib_width(t)) != 0; t += width) {
        const unsigned c = letter(_lib_character(t));
        if (width == 2) t[0] = (byte)(c >> 8);
        t[width - 1] = (byte)c;
    }
    return text;
}
byte *__cdecl _mbslwr(byte *text) { return change(text, _mbctolower); }
byte *__cdecl _mbsupr(byte *text) { return change(text, _mbctoupper); }
