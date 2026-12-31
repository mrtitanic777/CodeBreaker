/* signal.h, setjmp.h and assert.h. The argument says how the program ends. */
#include <assert.h>
#include <errno.h>
#include <float.h>
#include <setjmp.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>

static jmp_buf place;
static double nothing;

static void told(int number) { printf("told of %d, then %d\n", number, signal(number, SIG_DFL) == SIG_DFL); }
static void back(int number) {
    printf("back from %d\n", number);
    longjmp(place, number);
}
static void divided(int number, int code) {
    printf("%d %x\n", number, code);
    _fpreset();
    longjmp(place, 1);
}
#define WITH_CODE(handler) ((void(__cdecl *)(int))(handler))

static int deep(int more) {
    volatile int here = more;
    if (more == 0) longjmp(place, 77);
    return deep(more - 1) + here;
}

int main(int argc, char **argv) {
    static const int all[] = {SIGINT, SIGILL, SIGFPE, SIGSEGV, SIGTERM, SIGBREAK, SIGABRT, 0, 1, 3, 23, -1};
    register int kept = 7;
    int i, came;
    for (i = 0; i < 12; ++i) {
        void(__cdecl * before)(int) = signal(all[i], told);
        printf("signal %d: %d errno %d; ", all[i], (int)before, errno);
        errno = 0;
        before = signal(all[i], SIG_IGN);
        came = raise(all[i]);
        printf("%d, raise %d errno %d; ", before == told, came, errno);
        errno = 0;
        signal(all[i], told);
        came = raise(all[i]);
        printf("raise %d errno %d\n", came, errno);
        errno = 0;
    }
    came = setjmp(place);
    printf("setjmp %d %d\n", came, kept);
    if (came == 0) longjmp(place, 0);
    if (came == 1) deep(20);

    signal(SIGSEGV, back);
    if (setjmp(place) == 0) *(int *)0 = 1;
    printf("default again: %d\n", signal(SIGSEGV, SIG_DFL) == SIG_DFL);

    signal(SIGFPE, WITH_CODE(divided));
    if (setjmp(place) == 0) {
        const unsigned short stop_at_division = 0x27b;
        __asm { fldcw stop_at_division }
        nothing = 1 / nothing;
        printf("not here\n");
    }
    signal(SIGFPE, WITH_CODE(divided));
    if (setjmp(place) == 0) raise(SIGFPE);

    assert(argc > 0);
    if (argc < 2) return 0;
    fflush(stdout);
    signal(SIGFPE, SIG_DFL);
    switch (argv[1][0]) {
    case 'a': abort();
    case 't':
        signal(SIGABRT, told);
        abort();
    case 'i':
        signal(SIGABRT, SIG_IGN);
        abort();
    case 'n': assert(argc == 0);
    default: raise(atoi(argv[1]));
    }
    return 0;
}
