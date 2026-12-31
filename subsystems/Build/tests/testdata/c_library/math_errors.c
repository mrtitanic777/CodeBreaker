/* A program's own _matherr: what it is told, and what its answer does. */
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static int has_two(const char *name) { return strcmp(name, "pow") == 0 || strcmp(name, "atan2") == 0 || strcmp(name, "fmod") == 0 || strcmp(name, "ldexp") == 0; }

int __cdecl _matherr(struct _exception *e) {
    printf("[%d %s %g", e->type, e->name, e->arg1);
    if (has_two(e->name)) printf(" %g", e->arg2);       /* (of one with one argument, arg2 is anything) */
    if (e->type != _UNDERFLOW) printf(" %g", e->retval);
    printf("]");
    e->retval = 5;
    return e->arg1 != 1000;
}

static double nothing, none, endless;

#define SHOW(call)                              \
    result = call;                              \
    printf("%s %g %d\n", #call, result, errno); \
    errno = 0

int main(void) {
    double result;
    int i;
    endless = HUGE_VAL;
    none = nothing * endless;
    SHOW(sqrt(-1));
    SHOW(log(0));
    SHOW(log(-1));
    SHOW(log10(0));
    SHOW(log10(-2));
    SHOW(acos(2));
    SHOW(asin(-2));
    SHOW(exp(1000));
    SHOW(exp(1001));
    SHOW(exp(-1000));
    SHOW(exp(-740));
    SHOW(pow(0, -1));
    SHOW(pow(nothing, nothing));
    SHOW(pow(-2, .5));
    SHOW(pow(10, 400));
    SHOW(pow(-10, 401));
    SHOW(pow(10, -400));
    SHOW(sinh(1000));
    SHOW(sinh(-1001));
    SHOW(cosh(1000));
    SHOW(tanh(1000));
    SHOW(fmod(1, nothing));
    SHOW(fmod(endless, 1));
    SHOW(atan2(nothing, nothing));
    SHOW(tan(1e300));
    SHOW(sin(1e300));
    SHOW(sin(endless));
    SHOW(sin(none));
    SHOW(floor(endless));
    SHOW(ceil(none));
    SHOW(sqrt(none));
    SHOW(atan2(none, 1));
    SHOW(pow(none, 0));
    SHOW(pow(1, none));
    SHOW(ldexp(1, 5000));
    SHOW(ldexp(1, -5000));
    SHOW(ldexp(none, 1));
    SHOW(frexp(endless, &i));
    SHOW(modf(endless, &result));
    SHOW(fabs(none));
    SHOW(tan(1.5707963267948966));
    SHOW(atan(none));
    SHOW(tanh(none));
    return 0;
}
