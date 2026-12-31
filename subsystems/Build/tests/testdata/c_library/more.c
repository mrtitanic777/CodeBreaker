/* What programs of the time used beside standard C: search.h, the words of the coprocessor, _hypot, _cabs, the bits of a number, _searchenv, _mktemp. */
#include <direct.h>
#include <errno.h>
#include <fcntl.h>
#include <float.h>
#include <io.h>
#include <math.h>
#include <search.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static double none(void) { return HUGE_VAL - HUGE_VAL; }

static int __cdecl compare(const void *a, const void *b) {
    printf(" %d:%d", *(const int *)a, *(const int *)b);
    return *(const int *)a != *(const int *)b;
}

static void arrays(void) {
    static int all[8] = {5, 3, 9, 3};
    int key, *found;
    unsigned count = 4;
    for (key = 2; key <= 9; key += key == 2 ? 1 : 6) {
        found = (int *)_lfind(&key, all, &count, sizeof(int), compare);
        printf(" _lfind %d: %d of %u\n", key, found == 0 ? -1 : (int)(found - all), count);
    }
    for (key = 9; key >= 7; --key) {
        found = (int *)_lsearch(&key, all, &count, sizeof(int), compare);
        printf(" _lsearch %d: %d of %u, %d\n", key, (int)(found - all), count, *found);
    }
    count = 0;
    printf(" _lfind in nothing: %d\n", _lfind(&key, all, &count, sizeof(int), compare) != 0);
    found = (int *)_lsearch(&key, all, &count, sizeof(int), compare);
    printf(" _lsearch in nothing: %d of %u, %d\n", (int)(found - all), count, *found);
}

static void triangles(void) {
    static const double sides[][2] = {{3, 4}, {-3, 4}, {0, 0}, {0, -7}, {1e200, 1e200}, {1e-200, 1e-200}, {1, 1}, {1e300, 1}, {5e-324, 0}, {0.1, 0.2}};
    struct _complex z;
    int i;
    for (i = 0; i < (int)(sizeof(sides) / sizeof(sides[0])); ++i) {
        z.x = sides[i][0];
        z.y = sides[i][1];
        errno = 0;
        printf("_hypot %g %g: %.14g %d", z.x, z.y, _hypot(z.x, z.y), errno);
        printf(", _cabs %.14g\n", _cabs(z));
    }
    errno = 0;
    printf("_hypot too large: %d", _hypot(1.7e308, 1.7e308) == HUGE_VAL);
    printf(" %d\n", errno == ERANGE);
}

static void words(void) {
    const unsigned at_first = _control87(0, 0);
    double third = 3;
    volatile double tiny = 1, zero = 0, x;
    printf("precision %x rounding %x\n", at_first & _MCW_PC, at_first & _MCW_RC);
    _control87(_MCW_EM, _MCW_EM);
    printf("masks %x\n", _control87(0, 0) & _MCW_EM);
    _clear87();
    printf("clear %x\n", _status87() & (_SW_INEXACT | _SW_UNDERFLOW | _SW_OVERFLOW | _SW_ZERODIVIDE | _SW_INVALID));
    x = tiny / third;
    printf("a third %x %.17g\n", _status87() & (_SW_INEXACT | _SW_ZERODIVIDE | _SW_INVALID), x);
    x = tiny / zero;
    printf("by zero %x\n", _status87() & (_SW_ZERODIVIDE | _SW_INVALID));
    x = zero / zero;
    printf("cleared %x", _clear87() & (_SW_ZERODIVIDE | _SW_INVALID));
    printf(" %x\n", _status87() & (_SW_ZERODIVIDE | _SW_INVALID));
    printf("up %x", _control87(_RC_UP, _MCW_RC) & _MCW_RC);
    x = tiny / third;
    _control87(_RC_DOWN, _MCW_RC);
    tiny = tiny / third;
    _control87(_RC_NEAR, _MCW_RC);
    printf(" %.17g %.17g\n", x, tiny);
    printf("24 bits %x", _control87(_PC_24, _MCW_PC) & _MCW_PC);
    tiny = 1;
    x = tiny / third;
    printf(" 53 bits %x", _control87(_PC_53, _MCW_PC) & _MCW_PC);
    printf(" %.17g\n", x);
    printf("nothing changed %x\n", _control87(_RC_CHOP, 0) & (_MCW_RC | _MCW_PC));
    printf("as at first %d\n", (_control87(at_first, 0xffff | _MCW_PC | _MCW_RC | _MCW_IC | _MCW_EM) & (_MCW_RC | _MCW_PC)) == (at_first & (_MCW_RC | _MCW_PC)));
}

#ifdef _WIN32
/* (without the sign of a 0, which not every printf writes) */
static double plain(double x) { return x == 0 ? 0.0 : x; }

static void bits(void) {
    double all[13];
    int i;
    all[0] = 0;
    all[1] = -all[0];
    all[1] = _copysign(0.0, -1.0);
    all[2] = 1;
    all[3] = -1.5;
    all[4] = 1e-310;
    all[5] = -1e-310;
    all[6] = HUGE_VAL;
    all[7] = -HUGE_VAL;
    all[8] = none();
    all[9] = DBL_MAX;
    all[10] = DBL_MIN;
    all[11] = 5e-324;
    all[12] = 1234567;
    for (i = 0; i < 13; ++i) {
        const double x = all[i];
        printf("%d: %d %d %x %g %g", i, _finite(x) != 0, _isnan(x) != 0, _fpclass(x), plain(_chgsign(x)), plain(_copysign(x, -2.0)));
        printf(" %x %x", _fpclass(_chgsign(x)), _fpclass(_copysign(x, -2.0)));
        if (i != 0 && i != 1) printf(" %g", _logb(x));
        printf(" %g %g %g", plain(_scalb(x, 3)), plain(_scalb(x, -3)), plain(_scalb(x, 1100)));
        printf(" %.17g %.17g\n", _nextafter(x, HUGE_VAL), _nextafter(x, -HUGE_VAL));
    }
    printf("%g %g\n", _nextafter(1, 1), _nextafter(-0.0, 1));
    printf("%x", _controlfp(_RC_UP, _MCW_RC) & _MCW_RC);
    printf(" %x\n", _controlfp(_RC_NEAR, _MCW_RC) & _MCW_RC);
}
#endif

static void file(const char *name) { _close(_open(name, _O_CREAT | _O_WRONLY, _S_IREAD | _S_IWRITE)); }
static void found(const char *what, const char *path) {
    static char here[260];
    _getcwd(here, sizeof(here));
    if (_strnicmp(path, here, strlen(here)) == 0) printf("%s: here%s\n", what, path + strlen(here));
    else printf("%s: [%s]\n", what, path);
}

static void paths(void) {
    static char path[260], name[40];
    int i;
    _mkdir("m1");
    _mkdir("m2");
    file("m0.txt");
    file("m1\\m1.txt");
    file("m2\\m1.txt");
    file("m2\\m2.txt");
    _putenv("OWN=m1;m2\\;;nowhere");
    _searchenv("m0.txt", "OWN", path);
    found("here", path);
    _searchenv("m1.txt", "OWN", path);
    found("the first", path);
    _searchenv("m2.txt", "OWN", path);
    found("the second", path);
    strcpy(path, "before");
    _searchenv("m3.txt", "OWN", path);
    found("nowhere", path);
    _searchenv("m1.txt", "NOT_THERE", path);
    found("no variable", path);
    _searchenv("m2\\m2.txt", "OWN", path);
    found("with a folder", path);

    for (i = 0; i < 28; ++i) {
        char *result;
        strcpy(name, "tmXXXXXX");
        result = _mktemp(name);
        if (result == 0) printf("%d: none\n", i);
        else {
            if (i < 3 || i > 25) printf("%d: %.3s %d %d\n", i, result, (int)strlen(result), result == name);
            file(result);
        }
    }
    strcpy(name, "tmXXX");
    printf("too few: %d\n", _mktemp(name) != 0);
    strcpy(name, "XXXXXXX");
    printf("one more: %d", _mktemp(name) != 0);
    printf(" %d\n", (int)strlen(name));
    strcpy(name, "XXXXXX.t");
    printf("not at the end: %d\n", _mktemp(name) != 0);
    strcpy(name, "short");
    printf("none: %d\n", _mktemp(name) != 0);
}

int main(void) {
    arrays();
    triangles();
    words();
#ifdef _WIN32
    bits();
#endif
    paths();
    return 0;
}
