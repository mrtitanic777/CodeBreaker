/* A program with wWinMain: what it is told. */
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>

static void show(const wchar_t *text) {
    for (; *text != 0; ++text)
        if (*text < 127) printf("%c", *text);
        else printf("(%04x)", *text);
}

int __stdcall wWinMain(void *program, void *before, wchar_t *line, int show_it) {
    int i;
    printf("%d %d [", program != 0, before != 0);
    show(line);
    printf("] %d %d %d", show_it > 0, __argc, __argv == 0);
    for (i = 1; i < __argc; ++i) {
        printf(" <");
        show(__wargv[i]);
        printf(">");
    }
    printf("\n");
    return (int)wcslen(line);
}
