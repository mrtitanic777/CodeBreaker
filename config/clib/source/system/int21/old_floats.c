/* _fieeetomsbin _fmsbintoieee _dieeetomsbin _dmsbintoieee: numbers as Microsoft's old BASIC wrote them, and back */
#include <math.h>

/* That form: the number itself, the sign in the place of the bit that is always 1, and behind it the exponent, 0 for the number 0. A float of ours has a bit
   more of an exponent there, a double three. */
#define MORE 2                          /* a half has the exponent 0x80 there and 0x7e here */

/* Not 0: the number is too large. One that is too small becomes 0. */
int __cdecl _fieeetomsbin(float *from, float *to) {
    const unsigned long bits = *(const unsigned long *)from;
    const unsigned exponent = (unsigned)(bits >> 23) & 0xff;
    if (exponent > 0xff - MORE) return 1;
    *(unsigned long *)to = exponent == 0 ? 0 : (unsigned long)(exponent + MORE) << 24 | (bits >> 31) << 23 | (bits & 0x7fffffUL);
    return 0;
}

int __cdecl _fmsbintoieee(float *from, float *to) {
    const unsigned long bits = *(const unsigned long *)from;
    const unsigned exponent = (unsigned)(bits >> 24);
    if (exponent == 0) {
        *(unsigned long *)to = 0;
        return 0;
    }
    if (exponent <= MORE) return 1;
    *(unsigned long *)to = (unsigned long)(exponent - MORE) << 23 | (bits & 0x800000UL) << 8 | (bits & 0x7fffffUL);
    return 0;
}

int __cdecl _dieeetomsbin(double *from, double *to) {
    const unsigned long low = ((const unsigned long *)from)[0], high = ((const unsigned long *)from)[1];
    const int exponent = (int)(high >> 20 & 0x7ff) - 1023 + 127 + MORE;
    unsigned long *const words = (unsigned long *)to;
    if (exponent > 0xff) return 1;
    if (exponent <= 0) {
        words[0] = words[1] = 0;
        return 0;
    }
    words[1] = (unsigned long)exponent << 24 | (high >> 31) << 23 | (high & 0xfffffUL) << 3 | low >> 29;
    words[0] = low << 3;
    return 0;
}

int __cdecl _dmsbintoieee(double *from, double *to) {
    const unsigned long low = ((const unsigned long *)from)[0], high = ((const unsigned long *)from)[1];
    const unsigned exponent = (unsigned)(high >> 24);
    unsigned long *const words = (unsigned long *)to;
    if (exponent == 0) {
        words[0] = words[1] = 0;
        return 0;
    }
    words[1] = (unsigned long)(exponent - MORE - 127 + 1023) << 20 | (high & 0x800000UL) << 8 | (high & 0x7fffffUL) >> 3;
    words[0] = high << 29 | low >> 3;
    return 0;
}
