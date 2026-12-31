/* numbers.h -- what the functions of math.h share. */
#ifndef NUMBERS_H
#define NUMBERS_H

#include <math.h>
#include "../library.h"

/* The bits of a double: words[1] has the sign, 11 bits of the exponent and the upper bits of the number. */
union bits {
    double value;
    unsigned long words[2];
};
#define IS_ENDLESS_OR_NONE(b) (((b).words[1] & 0x7ff00000UL) == 0x7ff00000UL)
#define IS_NONE(b) (IS_ENDLESS_OR_NONE(b) && (((b).words[1] & 0xfffffUL) | (b).words[0]) != 0)
#define IS_ENDLESS(b) (IS_ENDLESS_OR_NONE(b) && !IS_NONE(b))
#define IS_NEGATIVE(b) (((b).words[1] & 0x80000000UL) != 0)

/* Not a number; without an end, with this sign; 0 with this sign. */
double __cdecl _lib_none(void);
double __cdecl _lib_endless(int is_negative);
double __cdecl _lib_nothing(int is_negative);

/* Tells _matherr, or sets errno. What the function is to give. */
double __cdecl _lib_wrong(int type, char *name, double x, double y, double result);
/* The end of a function whose result was computed from ordinary numbers: it may be too large or too small. */
double __cdecl _lib_checked(char *name, double x, double y, double result);

/* 0: no whole number. 1: an odd one. 2: an even one. */
int __cdecl _lib_whole_kind(double value);

/* From here on nothing is left of an angle: 2 to the 63rd, and in 16 bits to the 31st. */
#ifdef _LIB_16
#define LOST 0x41e00000UL
#else
#define LOST 0x43e00000UL
#endif

/* ---- what the processor does (processor.c). Ordinary numbers only; the result is rounded once, at its end. */
double __cdecl _lib_x_sin(double x);            /* these three: below LOST */
double __cdecl _lib_x_cos(double x);
double __cdecl _lib_x_tan(double x);
double __cdecl _lib_x_atan2(double y, double x);
double __cdecl _lib_x_asin(double x);           /* -1 to 1 */
double __cdecl _lib_x_acos(double x);
double __cdecl _lib_x_log(double x);            /* above 0 */
double __cdecl _lib_x_log10(double x);
double __cdecl _lib_x_sqrt(double x);           /* not below 0 */
double __cdecl _lib_x_exp(double x);
double __cdecl _lib_x_pow(double x, double y);  /* x above 0 */
double __cdecl _lib_x_sinh(double x);
double __cdecl _lib_x_cosh(double x);
double __cdecl _lib_x_tanh(double x);
double __cdecl _lib_x_fmod(double x, double by);
double __cdecl _lib_x_scale(double x, int exponent);
double __cdecl _lib_x_down(double x);
double __cdecl _lib_x_up(double x);

/* The functions that the compiler may call with its arguments in the processor for numbers (_CIpow), and by their usual names. */
double __cdecl _lib_exp(double x);
double __cdecl _lib_pow(double x, double y);
double __cdecl _lib_fmod(double x, double y);
double __cdecl _lib_asin(double x);
double __cdecl _lib_acos(double x);
double __cdecl _lib_sinh(double x);
double __cdecl _lib_cosh(double x);
double __cdecl _lib_tanh(double x);

#endif
