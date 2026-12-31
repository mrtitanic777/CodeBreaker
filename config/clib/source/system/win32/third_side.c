/* _lib_x_third_side: the root of two squares together, by the 80387 */
#include "../../math/numbers.h"

/* (with 64 bits and an exponent of 15, where the square of any double has room) */
double __cdecl _lib_x_third_side(double x, double y) {
    unsigned short was, all = 0x37f;
    double result;
    __asm {
        fnstcw was
        fldcw all
        fld x
        fmul st, st(0)
        fld y
        fmul st, st(0)
        faddp st(1), st
        fsqrt
        fstp result
        fnclex
        fldcw was
    }
    return result;
}
