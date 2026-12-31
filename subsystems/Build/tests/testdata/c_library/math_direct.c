/* The functions of math.h that a compiler calls with the arguments in the processor for numbers: the last one on top, the result there, too. */
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

void __cdecl _CIacos(void);
void __cdecl _CIasin(void);
void __cdecl _CIcosh(void);
void __cdecl _CIexp(void);
void __cdecl _CIfmod(void);
void __cdecl _CIpow(void);
void __cdecl _CIsinh(void);
void __cdecl _CItanh(void);

typedef void(__cdecl *direct)(void);

/* The result, and whether the processor for numbers is empty again (its state says which place is on top). */
static double call(direct f, int count, double x, double y, int *is_empty) {
    unsigned short before, after;
    double result;
    __asm {
        fnstsw before
        fld x
        cmp count, 2
        jne one
        fld y
    one:
        call f
        fstp result
        fnstsw after
    }
    *is_empty = ((before ^ after) & 0x3800) == 0;
    return result;
}

static void show(const char *name, direct f, int count, double x, double y) {
    unsigned long bits[2];
    int is_empty;
    double result;
    errno = 0;
    result = call(f, count, x, y, &is_empty);
    memcpy(bits, &result, 8);
    if ((bits[1] & 0x7ff00000) == 0x7ff00000 && ((bits[1] & 0xfffff) | bits[0]) != 0) printf("%s(%g, %g) none %d %d\n", name, x, y, errno, is_empty);
    else printf("%s(%g, %g) %lx.%lx %d %d\n", name, x, y, bits[1], bits[0], errno, is_empty);
}

int main(void) {
    static const double x[] = {0.0625, 0.7, -0.3, 1, 2.5, -7, 19.25, 710, 800, -800};
    int i, k;
    for (i = 0; i < 10; ++i) {
        show("acos", _CIacos, 1, x[i], 0);
        show("asin", _CIasin, 1, x[i], 0);
        show("cosh", _CIcosh, 1, x[i], 0);
        show("exp", _CIexp, 1, x[i], 0);
        show("sinh", _CIsinh, 1, x[i], 0);
        show("tanh", _CItanh, 1, x[i], 0);
        for (k = 0; k < 10; k += 2) {
            show("fmod", _CIfmod, 2, x[i], x[k]);
            show("pow", _CIpow, 2, x[i], x[k]);
        }
    }
    show("fmod", _CIfmod, 2, 1, 0);
    show("pow", _CIpow, 2, 0, -1);
    return 0;
}
