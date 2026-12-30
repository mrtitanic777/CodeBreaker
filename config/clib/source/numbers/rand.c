/* rand: a number by chance */
#include <stdlib.h>
#include "../library.h"

/* (the numbers of Microsoft's library: games and tests count on them) */
int __cdecl rand(void) {
    struct thread *mine = _sys_thread();
    mine->chance = (mine->chance + 1) * 214013UL + 2531010UL;
    return (int)((mine->chance + 1) >> 16 & 0x7fff);
}
