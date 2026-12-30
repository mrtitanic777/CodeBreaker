/* math.h -- numbers with a point. */
#ifndef _INC_MATH
#define _INC_MATH

#include <_library.h>

#ifdef __cplusplus
extern "C" {
#endif

extern const double _HUGE;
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

int _LIB_CALL abs(int number);
long _LIB_CALL labs(long number);
double _LIB_CALL atof(const char *text);

#ifdef __cplusplus
}
#endif

#endif
