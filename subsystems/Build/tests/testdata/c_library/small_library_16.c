/* A DLL of 16-bit Windows that leaves its start and end to the library, or, as people wrote it for Windows 3.0, brings its own WEP. */
#include <windows.h>
#include <stdlib.h>
#include <string.h>

LPSTR FAR PASCAL __export Work(double number) {
    static char text[10];
    char *block = malloc(10);
    if (block == 0) return "no room";
    memset(block, 'a' + (int)number, 9);
    block[9] = 0;
    strcpy(text, block);
    free(block);
    return text;
}
LPSTR FAR PASCAL __export Block(int size) { return size == 20 ? "twenty" : "?"; }
LPSTR FAR PASCAL __export More(void) { return "no more"; }

#ifdef OWN_END
int FAR PASCAL LibMain(HINSTANCE me, WORD data, WORD heap, LPSTR line) {
    if (heap != 0) UnlockData(0);
    return 1;
}
int FAR PASCAL __export WEP(int why) {
    MessageBox(NULL, "its own end", "library", MB_OK);
    return 1;
}
#endif
