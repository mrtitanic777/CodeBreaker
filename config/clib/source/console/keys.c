/* _getch _getche _ungetch _kbhit _putch _cputs: the console */
#include <conio.h>
#include <stdio.h>
#include "../library.h"

static int given_back = EOF;

int __cdecl _getch(void) {
    const int key = given_back;
    if (key == EOF) return _sys_key();
    given_back = EOF;
    return key;
}

/* (a key that was put back is on the screen already) */
int __cdecl _getche(void) {
    const int is_shown = given_back != EOF, key = _getch();
    return is_shown || key == EOF ? key : _putch(key);
}

int __cdecl _ungetch(int key) {
    if (key == EOF || given_back != EOF) return EOF;
    return given_back = key & 0xff;
}

int __cdecl _kbhit(void) { return given_back != EOF || _sys_key_waits(); }
int __cdecl _putch(int c) { return _sys_show((char)c) ? (unsigned char)c : EOF; }

int __cdecl _cputs(const char *text) {
    for (; *text != 0; ++text)
        if (!_sys_show(*text)) return EOF;
    return 0;
}
