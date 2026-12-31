/* win16.h -- what the library asks of 16-bit Windows, and what the parts of this system share. */
#ifndef WIN16_H
#define WIN16_H

#include "../int21/int21.h"

#define API int __far __pascal
#define API_LONG unsigned long __far __pascal

/* What WinMain is told (start.asm). */
extern unsigned __near _win16_program, __near _win16_before, __near _win16_show;
extern char __far *__near _win16_line;

#endif
