/* ungetch: the older name of _ungetch */
#include <conio.h>

int __cdecl ungetch(int key) { return _ungetch(key); }
