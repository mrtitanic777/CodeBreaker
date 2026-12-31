/* A DLL with the library in it: its start and end, a stream that is still open then, and threads that it did not begin. */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

__declspec(dllimport) int __stdcall WriteFile(void *file, const void *from, unsigned long count, unsigned long *done, void *overlapped);
__declspec(dllimport) void *__stdcall GetStdHandle(unsigned long which);

static FILE *open_one;
static char *kept;

/* (at once: the program's own output goes to the same place) */
static void say(const char *text) {
    unsigned long done;
    WriteFile(GetStdHandle((unsigned long)-11), text, strlen(text), &done, 0);
}
static void __cdecl last(void) {
    say("last of the dll\n");
    if (open_one != 0) fprintf(open_one, "and at its end\n");
}

int __stdcall DllMain(void *dll, unsigned long why, void *with_program) {
    char text[60];
    sprintf(text, "DllMain %lu %d\n", why, with_program != 0);
    say(text);
    if (why == 1) {
        atexit(last);
        kept = _strdup("kept");
    }
    return dll != 0;
}

__declspec(dllexport) int __cdecl work(int what) {
    char text[] = "a b";
    const char *word;
    switch (what) {
    case 0:
        open_one = fopen("dll.txt", "w");
        fprintf(open_one, "%s\n", kept);
        return 0;
    case 1:
        strtok(text, " ");
        errno = 12;
        word = strtok(0, " ");
        return errno * 100 + *word;
    case 2: _exit(9);
    default: exit(8);
    }
    return 0;
}
