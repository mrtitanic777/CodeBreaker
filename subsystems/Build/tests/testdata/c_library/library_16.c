/* A DLL of 16-bit Windows: the C library works on the stack of the program that calls. */
#include <windows.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static char all[1200], piece[80];
static int starts, numbers[12] = {7, 3, 9, 1, 12, 4, 11, 2, 8, 10, 6, 5};

static void at_end(void) { MessageBox(NULL, "at the end", "library", MB_OK); }

int FAR PASCAL LibMain(HINSTANCE me, WORD data, WORD heap, LPSTR line) {
    sprintf(piece, "start %d %d %d [%Fs]", ++starts, me != 0, heap, line);
    MessageBox(NULL, piece, "library", MB_OK);
    atexit(at_end);
    return 1;
}

int FAR PASCAL _WEP(int why) {
    sprintf(piece, "end %d", why);
    MessageBox(NULL, piece, "library", MB_OK);
    return 1;
}

static int __cdecl by_size(const void *a, const void *b) { return *(const int *)a - *(const int *)b; }

LPSTR FAR PASCAL __export Work(double number) {
    static char text[40], read[40], *behind;
    static FILE *f;
    int i;
    sprintf(all, "%d %5.2f %s %ld %e|", 42, number, "text", 123456789L, number / 3);
    qsort(numbers, 12, sizeof(int), by_size);
    for (i = 0; i < 12; ++i) sprintf(all + strlen(all), "%d ", numbers[i]);
    sprintf(piece, "|%.4f %.4f %.4f %s|", strtod("12.5e1rest", &behind), sqrt(number), pow(number, 3), behind);
    strcat(all, piece);
    f = fopen("library.txt", "w+");
    fprintf(f, "a line %d\nanother\n", 5);
    putw(0x4142, f);
    fseek(f, 0, SEEK_SET);
    fgets(read, sizeof(read), f);
    fgets(text, sizeof(text), f);
    sprintf(piece, "%s%s%ld %x|", read, text, ftell(f), getw(f));
    strcat(all, piece);
    fclose(f);
    remove("library.txt");
    f = fopen("library.txt", "r");
    sprintf(piece, "%d %d|", f != 0, errno);
    strcat(all, piece);
    putenv("LIBRARY=here");
    sprintf(piece, "|%s %s", getenv("LIBRARY"), getenv("NOTHERE") == 0 ? "none" : "?");
    strcat(all, piece);
    return all;
}

/* These two functions are not in the library for DLLs of 1.52c. */
#ifndef AS_IN_152C
LPSTR FAR PASCAL __export More(void) {
    static time_t when = 86400L * 365;
    static char text[40];
    static int a, b;
    static float c;
    sscanf("17 0x1F 2.75 word", "%d %i %f %s", &a, &b, &c, text);
    sprintf(all, "%d %d %.2f %s ", a, b, c, text);
    strftime(all + strlen(all), 80, "%Y-%m-%d %H:%M:%S %A", gmtime(&when));
    return all;
}
#endif

LPSTR FAR PASCAL __export Block(int size) {
    char *block = malloc(size);
    if (block == 0) return "no room";
    memset(block, 'x', size - 1);
    block[size - 1] = 0;
    strcpy(piece, block);
    free(block);
    return piece;
}
