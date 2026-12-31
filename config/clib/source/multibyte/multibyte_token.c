/* _mbstok: the words of a text, one with each call */
#include "multibyte.h"

byte *__cdecl _mbstok(byte *in, const byte *between) {
    unsigned char **const next = &_sys_thread()->next_double_word;
    byte *const word = _mbsspnp(in != 0 ? in : *next != 0 ? *next : (byte *)"", between);
    byte *end;
    int width;
    if (word == 0) {
        *next = 0;
        return 0;
    }
    end = word + _mbscspn(word, between);
    width = _lib_width(end);
    *next = end + width;
    *end = 0;
    return word;
}
