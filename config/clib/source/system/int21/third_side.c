/* _lib_x_third_side: the root of two squares together, by the 80287 */
#include "../../math/numbers.h"

/* (with 64 bits and an exponent of 15, where the square of any double has room) */
real __cdecl _lib_x_third_side(real x, real y) {
    unsigned was, all = 0x137f;
    real result;
    __asm {
        fstcw was
        fldcw all
        fld x
        fmul st, st(0)
        fld y
        fmul st, st(0)
        faddp st(1), st
        fsqrt
        fstp result
        fclex
        fldcw was
    }
    return result;
}
