/* _control87 _status87 _clear87: the two words of the coprocessor */
#include <float.h>

/* (it gives the word as it was before; in 32 bits, as it is afterwards) */
unsigned int __cdecl _control87(unsigned int wanted, unsigned int which) {
    unsigned before, state;
    __asm fstcw before
    __asm fwait
    if (which != 0) {
        state = (before & ~which) | (wanted & which);
        __asm fldcw state
    }
    return before;
}

unsigned int __cdecl _status87(void) {
    unsigned state;
    __asm fstsw state
    __asm fwait
    return state;
}

unsigned int __cdecl _clear87(void) {
    const unsigned state = _status87();
    __asm fclex
    return state;
}
