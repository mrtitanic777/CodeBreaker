/* A program with WinMain: what it is told. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void __cdecl last(void) { printf("last\n"); }

int __stdcall WinMain(void *program, void *before, char *line, int show) {
    int i;
    atexit(last);
    printf("%d %d [%s] %d %d", program != 0, before != 0, line, show > 0, __argc);
    for (i = 1; i < __argc; ++i) printf(" <%s>", __argv[i]);
    printf("\n");
    return (int)strlen(line);
}
