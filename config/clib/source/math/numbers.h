/* numbers.h -- what the functions of math.h share. */
#ifndef NUMBERS_H
#define NUMBERS_H

#include <math.h>
#include "../library.h"

/* The sources of math.h are written for a number of the kind `real`. In 16 bits they are translated twice: the folder system/int21/long_double does it
   once more with LONG_NUMBERS, and gives sinl and the others, for a long double of 80 bits. */
#ifndef LONG_NUMBERS
typedef double real;
#define NAME(name) name
#define LARGEST HUGE_VAL

/* The bits: words[1] has the sign, 11 bits of the exponent and the upper bits of the number. */
union bits {
    real value;
    unsigned long words[2];
};
#define EXPONENT(b) ((int)((b).words[1] >> 20 & 0x7ff))
#define EXPONENT_OF_A_HALF 1022
#define MAKE_A_HALF(b) ((b).words[1] = ((b).words[1] & 0x800fffffUL) | 0x3fe00000UL)     /* from 0.5 to 1, that is */
#define IS_ENDLESS_OR_NONE(b) (((b).words[1] & 0x7ff00000UL) == 0x7ff00000UL)
#define IS_NONE(b) (IS_ENDLESS_OR_NONE(b) && (((b).words[1] & 0xfffffUL) | (b).words[0]) != 0)
#define IS_NEGATIVE(b) (((b).words[1] & 0x80000000UL) != 0)
#define SET_SIGN(b) ((b).words[1] |= 0x80000000UL)
#define DROP_SIGN(b) ((b).words[1] &= 0x7fffffffUL)
#else
typedef long double real;
#define NAME(name) name "l"
#define LARGEST _LHUGE_VAL

/* The number itself has 64 bits, with the one before the point; `top` the sign and 15 bits of the exponent. */
union bits {
    real value;
    struct {
        unsigned long words[2];
        unsigned short top;
    } in;
};
#define EXPONENT(b) ((b).in.top & 0x7fff)
#define EXPONENT_OF_A_HALF 16382
#define MAKE_A_HALF(b) ((b).in.top = (unsigned short)(((b).in.top & 0x8000U) | 0x3ffe))
#define IS_ENDLESS_OR_NONE(b) (((b).in.top & 0x7fff) == 0x7fff)
#define IS_NONE(b) (IS_ENDLESS_OR_NONE(b) && (((b).in.words[1] & 0x7fffffffUL) | (b).in.words[0]) != 0)
#define IS_NEGATIVE(b) (((b).in.top & 0x8000U) != 0)
#define SET_SIGN(b) ((b).in.top |= 0x8000U)
#define DROP_SIGN(b) ((b).in.top &= 0x7fff)

/* The functions have names of their own then. (math.h was read before.) */
#define acos acosl
#define asin asinl
#define atan atanl
#define atan2 atan2l
#define ceil ceill
#define cos cosl
#define cosh coshl
#define exp expl
#define fabs fabsl
#define floor floorl
#define fmod fmodl
#define frexp frexpl
#define ldexp ldexpl
#define log logl
#define log10 log10l
#define modf modfl
#define pow powl
#define sin sinl
#define sinh sinhl
#define sqrt sqrtl
#define tan tanl
#define tanh tanhl
#define _exception _exceptionl
#define _matherr _matherrl
#define _lib_none _lib_none_long
#define _lib_endless _lib_endless_long
#define _lib_nothing _lib_nothing_long
#define _lib_wrong _lib_wrong_long
#define _lib_checked _lib_checked_long
#define _lib_whole_kind _lib_whole_kind_long
#define _lib_x_sin _lib_x_sin_long
#define _lib_x_cos _lib_x_cos_long
#define _lib_x_tan _lib_x_tan_long
#define _lib_x_atan2 _lib_x_atan2_long
#define _lib_x_asin _lib_x_asin_long
#define _lib_x_acos _lib_x_acos_long
#define _lib_x_log _lib_x_log_long
#define _lib_x_log10 _lib_x_log10_long
#define _lib_x_sqrt _lib_x_sqrt_long
#define _lib_x_exp _lib_x_exp_long
#define _lib_x_pow _lib_x_pow_long
#define _lib_x_sinh _lib_x_sinh_long
#define _lib_x_cosh _lib_x_cosh_long
#define _lib_x_tanh _lib_x_tanh_long
#define _lib_x_fmod _lib_x_fmod_long
#define _lib_x_scale _lib_x_scale_long
#define _lib_x_down _lib_x_down_long
#define _lib_x_up _lib_x_up_long
#define _lib_x_third_side _lib_x_third_side_long
#define _hypot _hypotl
#define _cabs _cabsl
#define _j0 _j0l
#define _j1 _j1l
#define _jn _jnl
#define _y0 _y0l
#define _y1 _y1l
#define _yn _ynl
#define _lib_bessel _lib_bessel_long
#define _lib_first_kind _lib_first_kind_long
#define _lib_second_kind _lib_second_kind_long
#define _complex _complexl
#define _lib_exp _lib_exp_long
#define _lib_pow _lib_pow_long
#define _lib_fmod _lib_fmod_long
#define _lib_asin _lib_asin_long
#define _lib_acos _lib_acos_long
#define _lib_sinh _lib_sinh_long
#define _lib_cosh _lib_cosh_long
#define _lib_tanh _lib_tanh_long
#endif
#define IS_ENDLESS(b) (IS_ENDLESS_OR_NONE(b) && !IS_NONE(b))

/* From here on nothing is left of an angle: 2 to the 63rd, and in 16 bits to the 31st. */
#ifdef _LIB_16
#define IS_LOST(b) (EXPONENT(b) >= EXPONENT_OF_A_HALF + 32)
#else
#define IS_LOST(b) (EXPONENT(b) >= EXPONENT_OF_A_HALF + 64)
#endif

/* Not a number; without an end, with this sign; 0 with this sign. */
real __cdecl _lib_none(void);
real __cdecl _lib_endless(int is_negative);
real __cdecl _lib_nothing(int is_negative);

/* Tells _matherr, or sets errno. What the function is to give. */
real __cdecl _lib_wrong(int type, char *name, real x, real y, real result);
/* The end of a function whose result was computed from ordinary numbers: it may be too large or too small. */
real __cdecl _lib_checked(char *name, real x, real y, real result);

/* 0: no whole number. 1: an odd one. 2: an even one. */
int __cdecl _lib_whole_kind(real value);

/* ---- what the processor does (processor.c). Ordinary numbers only; the result is rounded once, at its end. */
real __cdecl _lib_x_sin(real x);            /* these three: below LOST */
real __cdecl _lib_x_cos(real x);
real __cdecl _lib_x_tan(real x);
real __cdecl _lib_x_atan2(real y, real x);
real __cdecl _lib_x_asin(real x);           /* -1 to 1 */
real __cdecl _lib_x_acos(real x);
real __cdecl _lib_x_log(real x);            /* above 0 */
real __cdecl _lib_x_log10(real x);
real __cdecl _lib_x_sqrt(real x);           /* not below 0 */
real __cdecl _lib_x_exp(real x);
real __cdecl _lib_x_pow(real x, real y);  /* x above 0 */
real __cdecl _lib_x_sinh(real x);
real __cdecl _lib_x_cosh(real x);
real __cdecl _lib_x_tanh(real x);
real __cdecl _lib_x_fmod(real x, real by);
real __cdecl _lib_x_scale(real x, int exponent);
real __cdecl _lib_x_down(real x);
real __cdecl _lib_x_up(real x);
real __cdecl _lib_x_third_side(real x, real y);     /* above 0 */

/* The functions that the compiler may call with its arguments in the processor for numbers (_CIpow), and by their usual names. */
real __cdecl _lib_exp(real x);
real __cdecl _lib_pow(real x, real y);
real __cdecl _lib_fmod(real x, real y);
real __cdecl _lib_asin(real x);
real __cdecl _lib_acos(real x);
real __cdecl _lib_sinh(real x);
real __cdecl _lib_cosh(real x);
real __cdecl _lib_tanh(real x);

#endif
