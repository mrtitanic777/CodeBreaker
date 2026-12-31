/* int21.h -- DOS, as programs for it and for 16-bit Windows reach it. */
#ifndef INT21_H
#define INT21_H

#include "../../library.h"

/* The processor's registers, for the call and as they are after it. */
struct registers {
    unsigned ax, bx, cx, dx, si, di, ds, es;
};

/* Interrupt 21h. 0, or the error in ax when DOS says that there is one (the carry flag). */
int __cdecl _int21(struct registers __far *registers);
/* The same for a function with bx, cx and dx alone; `ax` gets its result, if that is wanted. */
int __cdecl _int21_short(unsigned ax, unsigned bx, unsigned cx, unsigned dx, unsigned *result);
/* ... and for one with an address in ds:dx. */
int __cdecl _int21_at(unsigned ax, unsigned bx, unsigned cx, const void __far *at, unsigned *result);

#define SEGMENT_OF(pointer) ((unsigned)((unsigned long)(const void __far *)(pointer) >> 16))
#define OFFSET_OF(pointer) ((unsigned)(unsigned long)(const void __far *)(pointer))
#define FAR_POINTER(segment, offset) ((void __far *)((unsigned long)(segment) << 16 | (unsigned)(offset)))

/* A date and time as DOS keeps them for files. */
void __cdecl _int21_time(unsigned date, unsigned time, struct sys_time *to);

#endif
