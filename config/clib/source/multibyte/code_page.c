/* _mbctype _setmbcp _getmbcp _lib_page_country: the code page for characters of two bytes */
#include <string.h>
#include "multibyte.h"

/* What each byte may be; [0] is EOF's, [c + 1] that of c. */
unsigned char _mbctype[257] = {0};
unsigned long _lib_page_country = 0;
static int current = 0;

/* The pages of East Asia, whatever this computer knows of them. Bytes are given as pairs from-to. */
static const struct {
    int page;
    unsigned long country;
    byte leads[8], trails[6];
} known[] = {{932, 0x411, {0x81, 0x9F, 0xE0, 0xFC}, {0x40, 0x7E, 0x80, 0xFC}},
             {936, 0x804, {0xA1, 0xFE}, {0xA1, 0xFE}},
             {949, 0x412, {0xA1, 0xFE}, {0xA1, 0xFE}},
             {950, 0x404, {0x81, 0xFE}, {0x40, 0x7E, 0xA1, 0xFE}},
             {1361, 0, {0x81, 0xD3, 0xD8, 0xDE, 0xE0, 0xF9}, {0x31, 0x7E, 0x81, 0xFE}}};

static void mark(const byte *pairs, int kind) {
    int c;
    for (; pairs[0] != 0; pairs += 2)
        for (c = pairs[0]; c <= pairs[1]; ++c) _mbctype[c + 1] |= kind;
}

int __cdecl _setmbcp(int page) {
    static const byte any[] = {1, 0xFE, 0}, marks[] = {0xA1, 0xA5, 0}, letters[] = {0xA6, 0xDF, 0};
    byte leads[12];
    int i, has_two;
    if (page == _MB_CP_ANSI) page = (int)_sys_page_of_windows();
    else if (page == _MB_CP_OEM) page = (int)_sys_page_of_dos();
    for (i = 0; i < sizeof(known) / sizeof(known[0]); ++i)
        if (known[i].page == page) {
            memset(_mbctype, 0, sizeof(_mbctype));
            mark(known[i].leads, _M1);
            mark(known[i].trails, _M2);
            if (page == _KANJI_CP) {
                mark(marks, _MP);
                mark(letters, _MS);
            }
            _lib_page_country = known[i].country;
            current = page;
            return 0;
        }
    has_two = page == _MB_CP_SBCS ? 0 : _sys_code_page((unsigned)page, leads);
    if (has_two < 0) return -1;
    memset(_mbctype, 0, sizeof(_mbctype));
    if (has_two) {
        mark(leads, _M1);
        mark(any, _M2);
    }
    _lib_page_country = 0;
    current = has_two ? page : 0;
    return 0;
}

int __cdecl _getmbcp(void) { return current; }

/* A program begins with the page of Windows. */
static void prepare(void) { _setmbcp(_MB_CP_ANSI); }
function _lib_prepare_characters = prepare;
