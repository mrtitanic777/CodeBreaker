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

#if !__STDC__                           /* the older names */
#define DOMAIN _DOMAIN
#define SING _SING
#define OVERFLOW _OVERFLOW
#define UNDERFLOW _UNDERFLOW
#define TLOSS _TLOSS
#define PLOSS _PLOSS
#endif

int _LIB_CALL abs(int number);
long _LIB_CALL labs(long number);
double _LIB_CALL atof(const char *text);

#ifdef __cplusplus
}
#endif

#endif
