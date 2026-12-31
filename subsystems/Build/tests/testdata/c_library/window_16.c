/* 16-bit Windows: a program with WinMain. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int PASCAL WinMain(HINSTANCE me, HINSTANCE before, LPSTR line, int show) {
    char all[160], *kept = malloc(40);
    FILE *f = fopen("window.txt", "w");
    strcpy(kept, "from the heap");
    fprintf(f, "%s %d\n", kept, 42);
    fclose(f);
    f = fopen("window.txt", "r");
    fgets(kept, 40, f);
    kept[strlen(kept) - 1] = 0;
    fclose(f);
    sprintf(all, "%s, %d %d %d [%Fs] %d %s %d %d %d %.3f", kept, me != 0, before != 0, show, (LPSTR)line, __argc, __argv[1], _osmode, _winmajor, _cpumode, 1.5 * show);
    MessageBox(NULL, all, "clib", MB_OK);
    free(kept);
    return 6;
}
