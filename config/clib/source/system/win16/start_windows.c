/* _win16_start: the start of a program with WinMain */
#include <stdlib.h>
#include "win16.h"

int __pascal WinMain(unsigned program, unsigned before, char __far *line, int show);

void __far __cdecl _win16_start(void) {
    _lib_begin();
    exit(WinMain(_win16_program, _win16_before, _win16_line, (int)_win16_show));
}
