/* conio.h -- the console itself, wherever input and output of the program lead. */
#ifndef _INC_CONIO
#define _INC_CONIO

#include <_library.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The next key, waited for. A key without a character gives two: 0 or 0xE0, then its number. */
int _LIB_CALL _getch(void);
int _LIB_CALL _getche(void);            /* and shows it */
int _LIB_CALL _kbhit(void);             /* whether there is one */
int _LIB_CALL _ungetch(int key);        /* one, for the next _getch */
int _LIB_CALL _putch(int c);
int _LIB_CALL _cputs(const char *text);
/* A line of up to line[0] - 1 characters goes to line + 2, and its length to line[1]. Gives line + 2. */
char *_LIB_CALL _cgets(char *line);
int _LIB_CALL _cprintf(const char *format, ...);    /* (a new line needs \r\n) */
int _LIB_CALL _cscanf(const char *format, ...);

#ifdef _LIB_16
/* The processor's ports: a byte, or two. */
int __cdecl _inp(unsigned port);
unsigned __cdecl _inpw(unsigned port);
int __cdecl _outp(unsigned port, int value);
unsigned __cdecl _outpw(unsigned port, unsigned value);
#else
/* The processor's ports: one, two or four bytes. (Windows NT and its successors give them to no program.) */
int _LIB_CALL _inp(unsigned short port);
unsigned short _LIB_CALL _inpw(unsigned short port);
unsigned long _LIB_CALL _inpd(unsigned short port);
int _LIB_CALL _outp(unsigned short port, int value);
unsigned short _LIB_CALL _outpw(unsigned short port, unsigned short value);
unsigned long _LIB_CALL _outpd(unsigned short port, unsigned long value);
#endif

#if !__STDC__                           /* the older names */
#ifdef _LIB_16
int __cdecl inp(unsigned port);
unsigned __cdecl inpw(unsigned port);
int __cdecl outp(unsigned port, int value);
unsigned __cdecl outpw(unsigned port, unsigned value);
#endif
int _LIB_CALL getch(void);
int _LIB_CALL getche(void);
int _LIB_CALL kbhit(void);
int _LIB_CALL ungetch(int key);
int _LIB_CALL putch(int c);
int _LIB_CALL cputs(const char *text);
char *_LIB_CALL cgets(char *line);
int _LIB_CALL cprintf(const char *format, ...);
int _LIB_CALL cscanf(const char *format, ...);
#endif

#ifdef __cplusplus
}
#endif

#endif
