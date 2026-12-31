/* _disable _enable _dos_getvect _dos_setvect: who answers an interrupt, and whether */
#include <dos.h>
#include "int21.h"

#ifdef _MSC_VER
#pragma function(_disable, _enable)
#endif

void __cdecl _disable(void) { __asm cli }
void __cdecl _enable(void) { __asm sti }

_LIB_VECTOR __cdecl _dos_getvect(unsigned number) {
    struct registers r = {0};
    r.ax = 0x3500 | (number & 0xff);
    _int21(&r);
    return (_LIB_VECTOR)FAR_POINTER(r.es, r.bx);
}

void __cdecl _dos_setvect(unsigned number, _LIB_VECTOR handler) { _int21_at(0x2500 | (number & 0xff), 0, 0, (const void __far *)handler, 0); }
