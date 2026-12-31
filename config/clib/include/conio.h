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

#if !__STDC__                           /* the older names */
int _LIB_CALL getch(void);
int _LIB_CALL getche(void);
int _LIB_CALL kbhit(void);
int _LIB_CALL ungetch(int key);
int _LIB_CALL putch(int c);
int _LIB_CALL cputs(const char *text);
#endif

#ifdef __cplusplus
}
#endif

#endif
