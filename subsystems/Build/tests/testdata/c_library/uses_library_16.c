/* 16-bit Windows: a program that calls library_16.c. */
#include <windows.h>

LPSTR FAR PASCAL Work(double);
LPSTR FAR PASCAL Block(int);
LPSTR FAR PASCAL More(void);

int PASCAL WinMain(HINSTANCE me, HINSTANCE before, LPSTR line, int show) {
    MessageBox(NULL, Work(2.0), "program", MB_OK);
    MessageBox(NULL, Work(-1.0), "program", MB_OK);
    MessageBox(NULL, Block(20), "program", MB_OK);
#ifndef AS_IN_152C
    MessageBox(NULL, More(), "program", MB_OK);
#endif
    return 3;
}
