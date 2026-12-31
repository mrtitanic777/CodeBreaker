/* _sys_code_page _sys_page_of_windows _sys_page_of_dos _sys_kinds _sys_letter _sys_order: what Windows knows of a code page and its letters */
#include <ctype.h>
#include "win32.h"
#include "../../multibyte/multibyte.h"

typedef struct {
    unsigned MaxCharSize;
    byte DefaultChar[2];
    byte LeadByte[12];
} CPINFO;
API BOOL SYSTEM GetCPInfo(unsigned page, CPINFO *to);
API unsigned SYSTEM GetACP(void);
API unsigned SYSTEM GetOEMCP(void);
API int SYSTEM MultiByteToWideChar(unsigned page, DWORD how, const byte *text, int bytes, wchar_t *to, int size);
API BOOL SYSTEM GetStringTypeA(DWORD country, DWORD what, const byte *text, int bytes, unsigned short *kinds);
API int SYSTEM LCMapStringA(DWORD country, DWORD how, const byte *text, int bytes, byte *to, int size);
API int SYSTEM CompareStringA(DWORD country, DWORD how, const byte *a, int a_bytes, const byte *b, int b_bytes);

#define KINDS_OF_CTYPE 1
#define FAIL_IF_WRONG 8
#define TO_SMALL 0x100
#define TO_LARGE 0x200
#define ANY_LETTER 1

int __cdecl _sys_code_page(unsigned page, byte leads[12]) {
    CPINFO info;
    int i;
    if (!GetCPInfo(page, &info)) return -1;
    for (i = 0; i < 12; ++i) leads[i] = info.LeadByte[i];
    leads[10] = 0;
    return info.MaxCharSize > 1;
}

unsigned __cdecl _sys_page_of_windows(void) { return GetACP(); }
unsigned __cdecl _sys_page_of_dos(void) { return GetOEMCP(); }

/* The bytes of `c`. 0: the page has no such character; the functions below would take it for a "?". */
static int bytes_of(unsigned c, byte text[2]) {
    wchar_t wide[2];
    text[0] = (byte)(c >> 8);
    text[1] = (byte)c;
    return MultiByteToWideChar((unsigned)_getmbcp(), FAIL_IF_WRONG, text, 2, wide, 2) == 1;
}

unsigned __cdecl _sys_kinds(unsigned long country, unsigned c) {
    byte text[2];
    unsigned short kinds[2];
    return bytes_of(c, text) && GetStringTypeA(country, KINDS_OF_CTYPE, text, 2, kinds) ? kinds[0] : 0;
}

unsigned __cdecl _sys_letter(unsigned long country, unsigned c, int is_large) {
    byte text[2], to[4];
    return bytes_of(c, text) && LCMapStringA(country, is_large ? TO_LARGE : TO_SMALL, text, 2, to, sizeof(to)) == 2 ? to[0] << 8 | to[1] : c;
}

static int is_right(unsigned page, const byte *text, size_t bytes) { return MultiByteToWideChar(page, FAIL_IF_WRONG, text, (int)bytes, 0, 0) != 0; }

int __cdecl _sys_order(unsigned long country, const byte *a, size_t a_bytes, const byte *b, size_t b_bytes, int is_any_letter) {
    const unsigned page = (unsigned)_getmbcp();
    int order;
    if (a_bytes == 0 || b_bytes == 0) return a_bytes != 0 ? 1 : b_bytes != 0 ? -1 : 0;
    if (!is_right(page, a, a_bytes) || !is_right(page, b, b_bytes)) return _NLSCMPERROR;
    order = CompareStringA(country, is_any_letter ? ANY_LETTER : 0, a, (int)a_bytes, b, (int)b_bytes);     /* 1, 2 or 3 */
    return order == 0 ? _NLSCMPERROR : order - 2;
}
