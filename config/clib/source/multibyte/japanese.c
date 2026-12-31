/* _ismbchira _ismbckata _ismbcsymbol _ismbcl0 _ismbcl1 _ismbcl2 _mbctohira _mbctokata _mbctombb _mbbtombc _mbcjistojms _mbcjmstojis: the characters of code page 932 */
#include "multibyte.h"

/* In the table of the standard JIS: up to where its signs go, the usual Kanji and the rarer ones. */
#define FIRST_KANJI 0x889F
#define LAST_USUAL 0x9872
#define FIRST_RARE 0x989F
#define LAST_RARE 0xEA9E

static int is_between(unsigned c, unsigned from, unsigned to) { return JAPANESE && c >= from && c <= to; }

int __cdecl _ismbchira(unsigned c) { return is_between(c, 0x829F, 0x82F1); }
int __cdecl _ismbckata(unsigned c) { return is_between(c, 0x8340, 0x8396) && c != 0x837F; }
int __cdecl _ismbcsymbol(unsigned c) { return is_between(c, 0x8141, 0x81AC) && c != 0x817F; }
int __cdecl _ismbcl0(unsigned c) { return is_between(c, 0x8140, FIRST_KANJI - 1) && _ismbclegal(c); }
int __cdecl _ismbcl1(unsigned c) { return is_between(c, FIRST_KANJI, LAST_USUAL) && _ismbclegal(c); }
int __cdecl _ismbcl2(unsigned c) { return is_between(c, FIRST_RARE, LAST_RARE) && _ismbclegal(c); }

/* Both scripts have their syllables in the same order; 7Fh is no second byte. */
unsigned __cdecl _mbctohira(unsigned c) {
    if (!_ismbckata(c) || c > 0x8393) return c;
    return c - (c > 0x837F) - 0x8340 + 0x829F;
}
unsigned __cdecl _mbctokata(unsigned c) {
    if (!_ismbchira(c)) return c;
    c += 0x8340 - 0x829F;
    return c + (c >= 0x837F);
}

/* The wide form of each byte: of the signs of ASCII, and of A1h to DFh. */
#define DIGITS 0x824F
#define LARGE_LETTERS 0x8260
#define SMALL_LETTERS 0x8281
static const struct {
    byte first;
    byte count;
    unsigned short wide[16];
} signs[] = {{' ', 16, {0x8140, 0x8149, 0x8168, 0x8194, 0x8190, 0x8193, 0x8195, 0x8166, 0x8169, 0x816A, 0x8196, 0x817B, 0x8143, 0x817C, 0x8144, 0x815E}},
             {':', 7, {0x8146, 0x8147, 0x8183, 0x8181, 0x8184, 0x8148, 0x8197}},
             {'[', 6, {0x816D, 0x818F, 0x816E, 0x814F, 0x8151, 0x8165}},
             {'{', 4, {0x816F, 0x8162, 0x8170, 0x8150}},
             {0xA1, 5, {0x8142, 0x8175, 0x8176, 0x8141, 0x8145}},
             {0xDE, 2, {0x814A, 0x814B}}};
#define FIRST_SYLLABLE 0xA6
static const unsigned short syllables[] = {
    0x8392, 0x8340, 0x8342, 0x8344, 0x8346, 0x8348, 0x8383, 0x8385, 0x8387, 0x8362, 0x815B, 0x8341, 0x8343, 0x8345, 0x8347, 0x8349, 0x834A, 0x834C, 0x834E,
    0x8350, 0x8352, 0x8354, 0x8356, 0x8358, 0x835A, 0x835C, 0x835E, 0x8360, 0x8363, 0x8365, 0x8367, 0x8369, 0x836A, 0x836B, 0x836C, 0x836D, 0x836E, 0x8371,
    0x8374, 0x8377, 0x837A, 0x837D, 0x837E, 0x8380, 0x8381, 0x8382, 0x8384, 0x8386, 0x8388, 0x8389, 0x838A, 0x838B, 0x838C, 0x838D, 0x838F, 0x8393};
#define COUNT(list) (sizeof(list) / sizeof(list[0]))

unsigned __cdecl _mbbtombc(unsigned c) {
    int i;
    if (!JAPANESE || c > 255) return c;
    if (c >= '0' && c <= '9') return c - '0' + DIGITS;
    if (c >= 'A' && c <= 'Z') return c - 'A' + LARGE_LETTERS;
    if (c >= 'a' && c <= 'z') return c - 'a' + SMALL_LETTERS;
    if (c >= FIRST_SYLLABLE && c < FIRST_SYLLABLE + COUNT(syllables)) return syllables[c - FIRST_SYLLABLE];
    for (i = 0; i < COUNT(signs); ++i)
        if (c >= signs[i].first && c < (unsigned)signs[i].first + signs[i].count) return signs[i].wide[c - signs[i].first];
    return c;
}

/* The byte whose wide form it is; 0: none. */
static unsigned narrow(unsigned c) {
    unsigned b;
    for (b = ' '; b < 0xE0; ++b)
        if (_mbbtombc(b) == c) return b;
    return 0;
}

/* A syllable that has no byte of its own becomes the one it is made from: without its marks, large for small, today's for an old one. */
unsigned __cdecl _mbctombb(unsigned c) {
    static const struct {
        unsigned short wide;
        byte is;
    } others[] = {{0x838E, 0xDC}, {0x8390, 0xB2}, {0x8391, 0xB4}, {0x8394, 0xB3}, {0x8395, 0xB6}, {0x8396, 0xB9}};
    unsigned from, b;
    int i;
    if (!JAPANESE || c <= 255) return c;
    from = _mbctokata(c);
    for (i = 0; i < COUNT(others); ++i)
        if (others[i].wide == from) return others[i].is;
    b = narrow(from);
    /* (in the table one with marks follows the one without) */
    if (b == 0 && _ismbckata(from)) b = narrow(from - 1);
    if (b == 0 && _ismbckata(from)) b = narrow(from - 2);
    return b != 0 ? b : c;
}

/* JIS has rows of 94 characters, each byte from 21h on. Two rows make one first byte here. */
unsigned __cdecl _mbcjistojms(unsigned c) {
    unsigned row = (c >> 8) - 0x21, place = (c & 255) - 0x21;
    if (!JAPANESE) return c;
    if (c > 0xFFFF || row >= 94 || place >= 94) return 0;
    place += row % 2 != 0 ? 0x9F : place < 0x3F ? 0x40 : 0x41;
    row = row / 2 + 0x81;
    return (row > 0x9F ? row + 0x40 : row) << 8 | place;
}

unsigned __cdecl _mbcjmstojis(unsigned c) {
    unsigned row = c >> 8, place = c & 255;
    if (!JAPANESE) return c;
    if (!_ismbclegal(c) || row > 0xEF) return 0;
    row = (row - (row > 0x9F ? 0xC1 : 0x81)) * 2;
    if (place >= 0x9F) {
        ++row;
        place -= 0x9F;
    } else place -= place > 0x7F ? 0x41 : 0x40;
    return (row + 0x21) << 8 | (place + 0x21);
}
