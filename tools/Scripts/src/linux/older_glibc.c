/* older_glibc.c -- lets a CodeBreaker built on a new Linux run on one from 2022 (glibc 2.34: Ubuntu 22.04, Debian 12, RHEL 9).
 *
 * The linker binds a program to the newest version of each C library function on the computer it is built on. A few that CodeBreaker and
 * the C++ library use have a version newer than 2.34; here is each under its name, passing the call to the version every glibc has. The
 * names are hidden: they answer this program or library alone. build_linux.sh links this file into every one, and package_linux.sh checks
 * that nothing newer than 2.34 is left. */
#if defined(__linux__) && defined(__x86_64__)
#include <stdarg.h>

#define CB_HERE __attribute__((visibility("hidden")))

/* glibc 2.38's names for C23's versions, which also read "0b101" when asked for base 0 or 2 */
extern long cb_strtol(const char *, char **, int) __asm__("strtol");
extern long long cb_strtoll(const char *, char **, int) __asm__("strtoll");
extern unsigned long cb_strtoul(const char *, char **, int) __asm__("strtoul");
extern unsigned long long cb_strtoull(const char *, char **, int) __asm__("strtoull");
extern int cb_vsscanf(const char *, const char *, va_list) __asm__("__isoc99_vsscanf");
CB_HERE long __isoc23_strtol(const char *s, char **end, int base) { return cb_strtol(s, end, base); }
CB_HERE long long __isoc23_strtoll(const char *s, char **end, int base) { return cb_strtoll(s, end, base); }
CB_HERE unsigned long __isoc23_strtoul(const char *s, char **end, int base) { return cb_strtoul(s, end, base); }
CB_HERE unsigned long long __isoc23_strtoull(const char *s, char **end, int base) { return cb_strtoull(s, end, base); }
CB_HERE int __isoc23_sscanf(const char *s, const char *format, ...) {
    va_list args;
    va_start(args, format);
    const int read = cb_vsscanf(s, format, args);
    va_end(args);
    return read;
}

/* (2.36; the C++ library's random numbers) */
extern int getentropy(void *, unsigned long);
extern void abort(void) __attribute__((noreturn));
CB_HERE unsigned int arc4random(void) {
    unsigned int number;
    if (getentropy(&number, sizeof number) != 0) abort();
    return number;
}

/* 2.38 and 2.35 made these faster; their results are the same, or a rounding apart */
__asm__(".symver cb_fmod,fmod@GLIBC_2.2.5");
__asm__(".symver cb_fmodf,fmodf@GLIBC_2.2.5");
__asm__(".symver cb_hypotf,hypotf@GLIBC_2.2.5");
extern double cb_fmod(double, double);
extern float cb_fmodf(float, float);
extern float cb_hypotf(float, float);
CB_HERE double fmod(double x, double y) { return cb_fmod(x, y); }
CB_HERE float fmodf(float x, float y) { return cb_fmodf(x, y); }
CB_HERE float hypotf(float x, float y) { return cb_hypotf(x, y); }
#endif
