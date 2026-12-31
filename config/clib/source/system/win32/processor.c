/* _lib_x_sin _lib_x_cos _lib_x_tan _lib_x_atan2 _lib_x_asin _lib_x_acos _lib_x_log _lib_x_log10 _lib_x_sqrt _lib_x_exp _lib_x_pow _lib_x_sinh _lib_x_cosh _lib_x_tanh _lib_x_fmod _lib_x_scale _lib_x_down _lib_x_up: math.h by the 80387 */
#include "../../math/numbers.h"

/* The processor computes with 64 bits here, whatever the program set, and without stopping at an error; then it is as it was. */
#define BEGIN \
    unsigned short was; \
    unsigned short all = 0x37f; \
    double result; \
    __asm fnstcw was \
    __asm fldcw all
#define END \
    __asm { fstp result } \
    __asm { fnclex } \
    __asm { fldcw was } \
    return result;

double __cdecl _lib_x_sin(double x) {
    BEGIN
    __asm {
        fld x
        fsin
    }
    END
}

double __cdecl _lib_x_cos(double x) {
    BEGIN
    __asm {
        fld x
        fcos
    }
    END
}

double __cdecl _lib_x_tan(double x) {
    BEGIN
    __asm {
        fld x
        fptan
        fstp st(0)
    }
    END
}

double __cdecl _lib_x_atan2(double y, double x) {
    BEGIN
    __asm {
        fld y
        fld x
        fpatan
    }
    END
}

/* The angle whose sides are x and the root of (1 - x)(1 + x). */
double __cdecl _lib_x_asin(double x) {
    BEGIN
    __asm {
        fld x
        fld1
        fsub st, st(1)
        fld1
        fadd st, st(2)
        fmulp st(1), st
        fsqrt
        fpatan
    }
    END
}

double __cdecl _lib_x_acos(double x) {
    BEGIN
    __asm {
        fld1
        fld x
        fsub st(1), st
        fld1
        fadd st, st(1)
        fmulp st(2), st
        fxch st(1)
        fsqrt
        fxch st(1)
        fpatan
    }
    END
}

double __cdecl _lib_x_log(double x) {
    BEGIN
    __asm {
        fldln2
        fld x
        fyl2x
    }
    END
}

double __cdecl _lib_x_log10(double x) {
    BEGIN
    __asm {
        fldlg2
        fld x
        fyl2x
    }
    END
}

/* (with 53 bits: a root is exact as rounded, but not when it is rounded twice) */
double __cdecl _lib_x_sqrt(double x) {
    static const unsigned short shorter = 0x27f;
    BEGIN
    __asm fldcw shorter
    __asm fld x
    __asm fsqrt
    END
}

/* From an exponent on top: 2 to that. The whole part and the rest are done apart. */
#define TWO_TO_THAT     \
    __asm fld st(0)     \
    __asm frndint       \
    __asm fsub st(1), st \
    __asm fxch st(1)    \
    __asm f2xm1         \
    __asm fld1          \
    __asm faddp st(1), st \
    __asm fscale        \
    __asm fstp st(1)

double __cdecl _lib_x_exp(double x) {
    BEGIN
    __asm fld x
    __asm fldl2e
    __asm fmulp st(1), st
    TWO_TO_THAT
    END
}

double __cdecl _lib_x_pow(double x, double y) {
    BEGIN
    __asm fld y
    __asm fld x
    __asm fyl2x
    TWO_TO_THAT
    END
}

/* The half of e to the x and of its inverse. */
double __cdecl _lib_x_cosh(double x) {
    static const float half = 0.5F;
    BEGIN
    __asm fld x
    __asm fabs
    __asm fldl2e
    __asm fmulp st(1), st
    TWO_TO_THAT
    __asm fld1
    __asm fdiv st, st(1)
    __asm faddp st(1), st
    __asm fmul half
    END
}

/* The same, one taken from the other. Near 0 that would leave few digits: there from E = e to the x less 1, as (E + E / (E + 1)) / 2. */
double __cdecl _lib_x_sinh(double x) {
    static const float half = 0.5F;
    const int is_small = x > -0.3 && x < 0.3;
    BEGIN
    __asm fld x
    __asm fldl2e
    __asm fmulp st(1), st
    if (is_small) {
        __asm f2xm1
        __asm fld st(0)
        __asm fld1
        __asm fadd st, st(1)
        __asm fdivp st(1), st
        __asm faddp st(1), st
    } else {
        TWO_TO_THAT
        __asm fld1
        __asm fdiv st, st(1)
        __asm fsubp st(1), st
    }
    __asm fmul half
    END
}

/* E / (E + 2) with E = e to the 2x less 1. */
double __cdecl _lib_x_tanh(double x) {
    static const float two = 2.0F;
    const int is_small = x > -0.3 && x < 0.3;
    BEGIN
    __asm fld x
    __asm fadd st, st(0)
    __asm fldl2e
    __asm fmulp st(1), st
    if (is_small) {
        __asm f2xm1
    } else {
        TWO_TO_THAT
        __asm fld1
        __asm fsubp st(1), st
    }
    __asm fld st(0)
    __asm fadd two
    __asm fdivp st(1), st
    END
}

/* (one step takes at most 63 bits off) */
double __cdecl _lib_x_fmod(double x, double by) {
    BEGIN
    __asm {
        fld by
        fld x
    more:
        fprem
        fnstsw ax
        test ah, 4
        jnz more
        fstp st(1)
    }
    END
}

double __cdecl _lib_x_scale(double x, int exponent) {
    BEGIN
    __asm {
        fild exponent
        fld x
        fscale
        fstp st(1)
    }
    END
}

/* To a whole number, by the two bits that say how the processor rounds. */
double __cdecl _lib_x_down(double x) {
    static const unsigned short down = 0x77f;
    BEGIN
    __asm fldcw down
    __asm fld x
    __asm frndint
    END
}

double __cdecl _lib_x_up(double x) {
    static const unsigned short up = 0xb7f;
    BEGIN
    __asm fldcw up
    __asm fld x
    __asm frndint
    END
}
