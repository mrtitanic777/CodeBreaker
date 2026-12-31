/* A program that computes with floating point: for DOS it needs a coprocessor, for Windows a coprocessor or WIN87EM.DLL. */
#ifdef _WINDOWS
#include <windows.h>
#endif
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static void say(const char *text) {
#ifdef _WINDOWS
    MessageBox(0, text, "floating", 0);
#else
    puts(text);
#endif
}

static int all(double x) {
    static const double numbers[] = {2147483648.0, 1e15, 7, 5000.5}, by[] = {708, 3, 7, 2.5};
    char text[250];
    double big = 1e308, nothing = 0;
    float f = (float)x / 7;
    long whole = (long)(x * 1000);
    int i, k, n;
    sprintf(text, "%f %g %g %ld %g", x, sqrt(x), f, whole, atof("2.5e-3"));
    say(text);
    sprintf(text, "%.12g %.12g %.12g %.12g %.12g", sin(x), cos(x), tan(x), atan2(x, 2.0), atan(x));
    say(text);
    sprintf(text, "%.12g %.12g %.12g %.12g %.12g", exp(x), log(x), log10(x), pow(x, 2.7), sinh(x));
    say(text);
    sprintf(text, "%.12g %.12g %g %g %g", asin(x / 10), tanh(x), fmod(100.0, x), floor(-x / 2), ceil(x / 2));
    say(text);
    sprintf(text, "%d %d %d", big * 10 > DBL_MAX, 1 / (nothing - 1 / big) < -DBL_MAX / 10, ldexp(1.0, -1060) > 0);
    say(text);
    for (i = 0; i < 4; ++i) {
        for (n = k = 0; k < 4; ++k) n += sprintf(text + n, "%g ", fmod(numbers[i], by[k]));
        say(text);
    }
    _fpreset();
    sprintf(text, "%g", x / 4);
    say(text);
    return 6;
}

#ifdef _WINDOWS
int PASCAL WinMain(HINSTANCE me, HINSTANCE before, LPSTR line, int show) { return all(1.5 * (show + 1)); }
#else
int main(int count, char **words) { return all(1.5 * (count > 0 ? 2 : 1)); }
#endif
