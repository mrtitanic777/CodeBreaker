/* _sys_program _sys_say: the program's name, and its last words */
#include "win16.h"

API GetModuleFileName(unsigned module, char __far *to, int size);
void __far __pascal FatalAppExit(unsigned action, const char __far *text);

size_t __cdecl _sys_program(char *to, size_t size) {
    char name[261];
    return _int21_give(to, size, name, (size_t)GetModuleFileName(_win16_program, name, sizeof(name)));
}

/* A box, for there is no error output. The program ends when it is read, and all that call this want that. */
void __cdecl _sys_say(const char *text) { FatalAppExit(0, text); }
