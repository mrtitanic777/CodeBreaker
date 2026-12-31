/* stack_top.h -- what the parts of the DOS system share. */
#ifndef STACK_TOP_H
#define STACK_TOP_H

extern unsigned __near _dos_stack_top;        /* in DGROUP: behind this stands nothing of the program */
extern unsigned __near _dos_data_end;         /* and here ends what it has of DGROUP */

#endif
