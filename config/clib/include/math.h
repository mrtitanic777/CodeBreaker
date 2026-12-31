/* math.h -- numbers with a point. */
#ifndef _INC_MATH
#define _INC_MATH

#include <_library.h>

#ifdef __cplusplus
extern "C" {
#endif

extern const double _LIB_NEAR _HUGE;
#define HUGE_VAL _HUGE

double _LIB_CALL acos(double x);
double _LIB_CALL asin(double x);
double _LIB_CALL atan(double x);
double _LIB_CALL ceil(double x);
double _LIB_CALL cos(double x);
double _LIB_CALL cosh(double x);
double _LIB_CALL exp(double x);
double _LIB_CALL fabs(double x);
double _LIB_CALL floor(double x);
double _LIB_CALL log(double x);
double _LIB_CALL log10(double x);
double _LIB_CALL sin(double x);
double _LIB_CALL sinh(double x);
double _LIB_CALL sqrt(double x);
double _LIB_CALL tan(double x);
double _LIB_CALL tanh(double x);
double _LIB_CALL atan2(double y, double x);
double _LIB_CALL fmod(double x, double y);
double _LIB_CALL pow(double x, double y);
double _LIB_CALL frexp(double x, int *exponent);
double _LIB_CALL ldexp(double x, int exponent);
double _LIB_CALL modf(double x, double *whole);

/* The same for a long double. In 32 bits that is a double. */
#ifdef _LIB_16
extern const long double __near _LHUGE;
#define _LHUGE_VAL _LHUGE
long double __cdecl acosl(long double x);
long double __cdecl asinl(long double x);
long double __cdecl atanl(long double x);
long double __cdecl ceill(long double x);
long double __cdecl cosl(long double x);
long double __cdecl coshl(long double x);
long double __cdecl expl(long double x);
long double __cdecl fabsl(long double x);
long double __cdecl floorl(long double x);
long double __cdecl logl(long double x);
long double __cdecl log10l(long double x);
long double __cdecl sinl(long double x);
long double __cdecl sinhl(long double x);
long double __cdecl sqrtl(long double x);
long double __cdecl tanl(long double x);
long double __cdecl tanhl(long double x);
long double __cdecl atan2l(long double y, long double x);
long double __cdecl fmodl(long double x, long double y);
long double __cdecl powl(long double x, long double y);
long double __cdecl frexpl(long double x, int *exponent);
long double __cdecl ldexpl(long double x, int exponent);
long double __cdecl modfl(long double x, long double *whole);
#else
#define _LHUGE_VAL ((long double)HUGE_VAL)
#define acosl(x) ((long double)acos((double)(x)))
#define asinl(x) ((long double)asin((double)(x)))
#define atanl(x) ((long double)atan((double)(x)))
#define ceill(x) ((long double)ceil((double)(x)))
#define cosl(x) ((long double)cos((double)(x)))
#define coshl(x) ((long double)cosh((double)(x)))
#define expl(x) ((long double)exp((double)(x)))
#define fabsl(x) ((long double)fabs((double)(x)))
#define floorl(x) ((long double)floor((double)(x)))
#define logl(x) ((long double)log((double)(x)))
#define log10l(x) ((long double)log10((double)(x)))
#define sinl(x) ((long double)sin((double)(x)))
#define sinhl(x) ((long double)sinh((double)(x)))
#define sqrtl(x) ((long double)sqrt((double)(x)))
#define tanl(x) ((long double)tan((double)(x)))
#define tanhl(x) ((long double)tanh((double)(x)))
#define atan2l(y, x) ((long double)atan2((double)(y), (double)(x)))
#define fmodl(x, y) ((long double)fmod((double)(x), (double)(y)))
#define powl(x, y) ((long double)pow((double)(x), (double)(y)))
#define frexpl(x, exponent) ((long double)frexp((double)(x), exponent))
#define ldexpl(x, exponent) ((long double)ldexp((double)(x), exponent))
#define modfl(x, whole) ((long double)modf((double)(x), (double *)(whole)))
#endif

/* The root of x * x + y * y; the same for a number with an imaginary part. */
struct _complex {
    double x, y;
};
double _LIB_CALL _hypot(double x, double y);
double _LIB_CALL _cabs(struct _complex number);
#ifdef _LIB_16
struct _complexl {
    long double x, y;
};
long double __cdecl _hypotl(long double x, long double y);
long double __cdecl _cabsl(struct _complexl number);
#endif

/* The Bessel functions of the first kind and of the second, of the orders 0, 1 and n. */
double _LIB_CALL _j0(double x);
double _LIB_CALL _j1(double x);
double _LIB_CALL _jn(int n, double x);
double _LIB_CALL _y0(double x);
double _LIB_CALL _y1(double x);
double _LIB_CALL _yn(int n, double x);
#ifdef _LIB_16
long double __cdecl _j0l(long double x);
long double __cdecl _j1l(long double x);
long double __cdecl _jnl(int n, long double x);
long double __cdecl _y0l(long double x);
long double __cdecl _y1l(long double x);
long double __cdecl _ynl(int n, long double x);
#endif

/* What went wrong in one of these functions. A program may have a function _matherr of its own: it is told, may change the result
   that the function gives, and errno is set only if it returns 0. */
struct _exception {
    int type;
    char *name;                         /* the function's */
    double arg1, arg2;
    double retval;
};
#define _DOMAIN 1                       /* no result for this argument */
#define _SING 2                         /* the result is infinite */
#define _OVERFLOW 3                     /* too large */
#define _UNDERFLOW 4                    /* too small */
#define _TLOSS 5                        /* the argument is so large that nothing of the result is certain */
#define _PLOSS 6
int _LIB_CALL _matherr(struct _exception *what);
#ifdef _LIB_16
struct _exceptionl {
    int type;
    char *name;
    long double arg1, arg2;
    long double retval;
};
int __cdecl _matherrl(struct _exceptionl *what);
#endif

#if !__STDC__                           /* the older names */
#define DOMAIN _DOMAIN
#define SING _SING
#define OVERFLOW _OVERFLOW
#define UNDERFLOW _UNDERFLOW
#define TLOSS _TLOSS
#define PLOSS _PLOSS
#define complex _complex
double _LIB_CALL hypot(double x, double y);
double _LIB_CALL cabs(struct _complex number);
double _LIB_CALL j0(double x);
double _LIB_CALL j1(double x);
double _LIB_CALL jn(int n, double x);
double _LIB_CALL y0(double x);
double _LIB_CALL y1(double x);
double _LIB_CALL yn(int n, double x);
#ifdef _LIB_16
#define complexl _complexl
long double __cdecl hypotl(long double x, long double y);
int __cdecl fieeetomsbin(float *from, float *to);
int __cdecl fmsbintoieee(float *from, float *to);
int __cdecl dieeetomsbin(double *from, double *to);
int __cdecl dmsbintoieee(double *from, double *to);
long double __cdecl cabsl(struct _complexl number);
long double __cdecl j0l(long double x);
long double __cdecl j1l(long double x);
long double __cdecl jnl(int n, long double x);
long double __cdecl y0l(long double x);
long double __cdecl y1l(long double x);
long double __cdecl ynl(int n, long double x);
#endif
#endif

int _LIB_CALL abs(int number);
long _LIB_CALL labs(long number);
double _LIB_CALL atof(const char *text);
#ifdef _LIB_16
/* A number as Microsoft's old BASIC wrote it, and back. Not 0: there is none such, it is too large. */
int __cdecl _fieeetomsbin(float *from, float *to);
int __cdecl _fmsbintoieee(float *from, float *to);
int __cdecl _dieeetomsbin(double *from, double *to);
int __cdecl _dmsbintoieee(double *from, double *to);
long double __cdecl _atold(const char *text);
#endif

#ifdef __cplusplus
}
#endif

#endif
