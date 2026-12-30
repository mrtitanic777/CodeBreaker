/* What a program finds when it begins, and what runs when it ends. Without arguments, and with some. */
#include <stdlib.h>
#include "show.h"

static void one(void) { text("one\n"); }
static void two(void) { text("two\n"); }
static int three(void) {
    text("three\n");
    return 0;
}

static int same(const char *a, const char *b) {
    for (; *a == *b; ++a, ++b)
        if (*a == 0) return 1;
    return 0;
}

int main(int argc, char **argv, char **envp) {
    int i;
    for (i = 1; i < argc; ++i) {
        text("<");
        text(argv[i]);
        text(">");
    }
    number(argc);
    number(argv[argc] == 0);
    number(envp == _environ && argc == __argc && argv == __argv && argv[0][0] != 0);
    line();
    for (i = 0; envp[i] != 0; ++i)
        if (envp[i][0] == 'C' && envp[i][1] == 'B' && envp[i][2] == 'T') {
            text(envp[i]);
            line();
        }
    atexit(one);
    atexit(two);
    _onexit(three);
    for (i = 0; i < 40; ++i) malloc(100);
    if (argc > 1 && same(argv[1], "at-once")) _exit(3);
    if (argc > 1 && same(argv[1], "go-on")) {
        _cexit();
        text("still here\n");
        _exit(4);
    }
    return 5;
}
