/* _lib_x_sin _lib_x_cos _lib_x_tan _lib_x_atan2 _lib_x_asin _lib_x_acos _lib_x_log _lib_x_log10 _lib_x_sqrt _lib_x_exp _lib_x_pow _lib_x_sinh _lib_x_cosh _lib_x_tanh _lib_x_fmod _lib_x_scale _lib_x_down _lib_x_up: math.h by the 80287 */
#include "../../math/numbers.h"
#undef fabs                             /* (here it is an instruction) */

/* (0x1000: infinity has a sign, which an 80287 has to be told.) The processor computes with 64 bits here, whatever the program set, and without stopping at an error; then it is as it was. */
#define BEGIN \
    unsigned was, all = 0x137f; \
    real result; \
    __asm fstcw was \
    __asm fldcw all
#define END \
    __asm { fstp result } \
    __asm { fclex } \
    __asm { fldcw was }

/* ---- What an 80387 does with any number, an 80287 does with a few: fptan from 0 to a quarter of pi, fpatan with a smaller number by a
   larger one, f2xm1 from 0 to a half. These bring the numbers there. They take them from the processor's stack and leave the result on it. */

#define IS_BELOW 0x100                  /* what a comparison says */
#define IS_SAME 0x4000
static const float half = 0.5F;

/* The angle of a triangle, up to a half of pi: the side before it lies below, that beside it on top. Not both are 0. */
static void angle(void) {
    static const float quarter = 0.25F;
    unsigned status;
    __asm fcom st(1)
    __asm fstsw status
    __asm fwait
    if (status & IS_SAME) {
        __asm {
            fstp st(0)
            fstp st(0)
            fldpi
            fmul quarter
        }
    } else if (status & IS_BELOW) {
        __asm {
            fxch st(1)
            fpatan
            fldpi
            fmul half
            fsubrp st(1), st
        }
    } else {
        __asm fpatan
    }
}

#ifndef LONG_NUMBERS
/* The number that lies below times 2 to the whole number on top. In two steps, each within what a double holds: WIN87EM's fscale goes wrong beyond.
   And no further than any double goes, for an 80287 takes no exponent of more than 15 bits. */
static void scale(void) {
    static const float most = 2200.0F, least = -2200.0F;
    unsigned status, sign;
    __asm {
        ftst
        fstsw sign
        fld st(0)
        fabs
        fcomp most
        fstsw status
        fwait
    }
    if (!(status & IS_BELOW)) {
        __asm fstp st(0)
        if (sign & IS_BELOW) __asm fld least
        else __asm fld most
    }
    __asm {
        fld st(0)
        fmul half
        frndint
        fsub st(1), st                  ; one half of it, the other, the number
        fld1
        fscale
        fstp st(1)
        fmulp st(2), st
        fld1
        fscale
        fstp st(1)
        fmulp st(1), st
    }
}
#else
/* The same for a long double: by numbers that are 2 to a whole number, made of their bits. (No step but the last leaves the range that has all bits.) */
static void scale(void) {
    static const float most = 32767.0F;
    union bits power;
    unsigned status, sign;
    int by, step;
    __asm {
        ftst
        fstsw sign
        fld st(0)
        fabs
        fcomp most
        fstsw status
        fwait
    }
    if (status & IS_BELOW) {
        __asm fistp by
        __asm fwait
    } else {
        __asm fstp st(0)
        by = sign & IS_BELOW ? -32767 : 32767;
    }
    power.in.words[0] = 0;
    power.in.words[1] = 0x80000000UL;
    for (; by != 0; by -= step) {
        step = by > 16380 ? 16380 : by < -16380 ? -16380 : by;
        power.in.top = (unsigned short)(16383 + step);
        __asm {
            fld power.value
            fmulp st(1), st
            fwait
        }
    }
}
#endif

/* From the parts of an exponent, the whole one below, the rest on top: 2 to that. A rest below 0 is done as one by 2 to the opposite. */
static void two_to_parts(void) {
    unsigned status;
    __asm {
        ftst
        fstsw status
        fabs
        f2xm1
        fld1
        faddp st(1), st
        fwait
    }
    if (status & IS_BELOW) {
        __asm fld1
        __asm fdivrp st(1), st
    }
    __asm fxch st(1)
    scale();
}

/* From an exponent. */
static void two_to_that(void) {
    __asm {
        fld st(0)
        frndint
        fsub st(1), st
        fxch st(1)
    }
    two_to_parts();
}

/* From x: e to that. */
static void e_to_that(void) {
#ifndef LONG_NUMBERS
    __asm fldl2e
    __asm fmulp st(1), st
    two_to_that();
#else
    /* x by the logarithm of 2 has up to 14 bits before the point, which its rest would lose behind it. So the whole part goes first, by a logarithm in two parts:
       the first has 48 bits, so that it times that whole number is exact. */
    static const double first = 0.6931471805599436, second = 1.6885250050761978e-15;
    __asm {
        fldl2e
        fmul st, st(1)
        frndint
        fld first
        fmul st, st(1)
        fsubp st(2), st
        fld second
        fmul st, st(1)
        fsubp st(2), st
        fxch st(1)
        fldl2e
        fmulp st(1), st
    }
    two_to_parts();
#endif
}

/* ---- sine, cosine and tangent */

enum wanted { SINE, COSINE, TANGENT };

static real of_angle(real x, enum wanted wanted) {
    /* pi/2 in three parts; the first two have 33 bits, so that they times `halves` (31 bits) are exact */
    static const double inverse = 0.63661977236758134308, first = 1.57079632673412561417, second = 6.07710050630396597660e-11,
                        third = 2.02226624879595063154e-21;
    long halves;
    double left;
    BEGIN
    /* x less so many halves of pi: at most a quarter is left on either side */
    __asm {
        fld x
        fld inverse
        fmul st, st(1)
        frndint
        fist halves
        fld first
        fmul st, st(1)
        fsubp st(2), st
        fld second
        fmul st, st(1)
        fsubp st(2), st
        fmul third
        fsubp st(1), st
        fst left
        fabs
        fptan
        fwait
    }
    /* the tangent of that, without its sign, is st(1) by st */
    if (wanted == TANGENT) {
        if (halves & 1) __asm fxch st(1)
        __asm fdivp st(1), st
        END
        return (left < 0) == (int)(halves & 1) ? result : -result;
    }
    if (wanted == COSINE) ++halves;
    if (halves & 1) __asm fxch st(1)
    /* sine and cosine: one or the other of the two by the third side */
    __asm {
        fmul st, st(0)
        fld st(1)
        fmul st, st(0)
        faddp st(1), st
        fsqrt
        fdivp st(1), st
    }
    END
    if (!(halves & 1) && left < 0) result = -result;
    return halves & 2 ? -result : result;
}

real __cdecl _lib_x_sin(real x) { return x == 0 ? x : of_angle(x, SINE); }
real __cdecl _lib_x_cos(real x) { return of_angle(x, COSINE); }
real __cdecl _lib_x_tan(real x) { return x == 0 ? x : of_angle(x, TANGENT); }

/* ---- and back */

real __cdecl _lib_x_atan2(real y, real x) {
    union bits up, beside;
    up.value = y;
    beside.value = x;
    if (y == 0 && !IS_NEGATIVE(beside)) return y;
    {
        BEGIN
        __asm {
            fld y
            fabs
            fld x
            fabs
        }
        angle();
        if (IS_NEGATIVE(beside)) {
            __asm fldpi
            __asm fsubrp st(1), st
        }
        END
        return IS_NEGATIVE(up) ? -result : result;
    }
}

/* The angle whose sides are x and the root of (1 - x)(1 + x). */
real __cdecl _lib_x_asin(real x) {
    if (x == 0) return x;
    {
        BEGIN
        __asm {
            fld x
            fabs
            fld1
            fsub st, st(1)
            fld1
            fadd st, st(2)
            fmulp st(1), st
            fsqrt
        }
        angle();
        END
        return x < 0 ? -result : result;
    }
}

real __cdecl _lib_x_acos(real x) {
    BEGIN
    __asm {
        fld x
        fabs
        fld1
        fsub st, st(1)
        fld1
        fadd st, st(2)
        fmulp st(1), st
        fsqrt
        fxch st(1)
    }
    angle();
    if (x < 0) {
        __asm fldpi
        __asm fsubrp st(1), st
    }
    END
    return result;
}

/* ---- logarithms and powers */

real __cdecl _lib_x_log(real x) {
    BEGIN
    __asm {
        fldln2
        fld x
        fyl2x
    }
    END
    return result;
}

real __cdecl _lib_x_log10(real x) {
    BEGIN
    __asm {
        fldlg2
        fld x
        fyl2x
    }
    END
    return result;
}

/* (with the bits of the result: a root is exact as rounded, but not when it is rounded twice) */
real __cdecl _lib_x_sqrt(real x) {
#ifndef LONG_NUMBERS
    static const unsigned bits_of_it = 0x127f;
#else
    static const unsigned bits_of_it = 0x137f;
#endif
    BEGIN
    __asm {
        fldcw bits_of_it
        fld x
        fsqrt
    }
    END
    return result;
}

real __cdecl _lib_x_exp(real x) {
    BEGIN
    __asm {
        fld x
    }
    e_to_that();
    END
    return result;
}

real __cdecl _lib_x_pow(real x, real y) {
    BEGIN
    __asm {
        fld y
        fld x
        fyl2x
    }
    two_to_that();
    END
    return result;
}

/* The half of e to the x and of its inverse. */
real __cdecl _lib_x_cosh(real x) {
    BEGIN
    __asm {
        fld x
        fabs
    }
    e_to_that();
    __asm {
        fld1
        fdiv st, st(1)
        faddp st(1), st
        fmul half
    }
    END
    return result;
}

#define SMALL 0.17                      /* (e to twice that is 2 to less than a half) */

/* The same, one taken from the other. Near 0 that would leave few digits: there from E = e to the x less 1, as (E + E / (E + 1)) / 2. */
real __cdecl _lib_x_sinh(real x) {
    const int is_small = x > -SMALL && x < SMALL;
    BEGIN
    __asm {
        fld x
        fabs
    }
    if (is_small) {
        __asm {
            fldl2e
            fmulp st(1), st
            f2xm1
            fld st(0)
            fld1
            fadd st, st(1)
            fdivp st(1), st
            faddp st(1), st
        }
    } else {
        e_to_that();
        __asm {
            fld1
            fdiv st, st(1)
            fsubp st(1), st
        }
    }
    __asm fmul half
    END
    return x < 0 ? -result : result;
}

/* E / (E + 2) with E = e to the 2x less 1. */
real __cdecl _lib_x_tanh(real x) {
    static const float two = 2.0F;
    const int is_small = x > -SMALL && x < SMALL;
    BEGIN
    __asm {
        fld x
        fabs
        fadd st, st(0)
    }
    if (is_small) {
        __asm {
            fldl2e
            fmulp st(1), st
            f2xm1
        }
    } else {
        e_to_that();
        __asm fld1
        __asm fsubp st(1), st
    }
    __asm {
        fld st(0)
        fadd two
        fdivp st(1), st
    }
    END
    return x < 0 ? -result : result;
}

/* ---- and what is exact */

real __cdecl _lib_x_fmod(real x, real by) {
    unsigned status;
    BEGIN
    __asm fld by
    __asm fld x
    do {
        __asm {
            fprem
            fstsw status
            fwait
        }
    } while (status & 0x400);
    __asm fstp st(1)
    END
    return result;
}

real __cdecl _lib_x_scale(real x, int exponent) {
    BEGIN
    __asm {
        fld x
        fild exponent
    }
    scale();
    END
    return result;
}

/* To a whole number, by the two bits that say how the processor rounds. */
static real whole(real x, unsigned how) {
    BEGIN
    __asm {
        fldcw how
        fld x
        frndint
    }
    END
    return result;
}

real __cdecl _lib_x_down(real x) { return whole(x, 0x177f); }
real __cdecl _lib_x_up(real x) { return whole(x, 0x1b7f); }
