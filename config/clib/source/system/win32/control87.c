/* _control87 _controlfp _statusfp _clearfp: the two words of the processor for numbers, as float.h writes them */
#include <float.h>

struct pair {
    unsigned short ours;
    unsigned int theirs;
};
static const struct pair masks[] = {{0x01, _EM_INVALID}, {0x02, _EM_DENORMAL}, {0x04, _EM_ZERODIVIDE}, {0x08, _EM_OVERFLOW}, {0x10, _EM_UNDERFLOW}, {0x20, _EM_INEXACT},
                                    {0x0400, _RC_DOWN}, {0x0800, _RC_UP}, {0x1000, _IC_AFFINE}, {0, 0}};
static const struct pair errors[] = {{0x01, _SW_INVALID}, {0x02, _SW_DENORMAL}, {0x04, _SW_ZERODIVIDE}, {0x08, _SW_OVERFLOW}, {0x10, _SW_UNDERFLOW}, {0x20, _SW_INEXACT}, {0, 0}};

static unsigned int written(const struct pair *pair, unsigned short state) {
    unsigned int all = 0;
    for (; pair->ours != 0; ++pair)
        if (state & pair->ours) all |= pair->theirs;
    return all;
}

unsigned int __cdecl _control87(unsigned int wanted, unsigned int which) {
    const struct pair *pair;
    unsigned short state;
    unsigned int all;
    __asm fnstcw state
    all = written(masks, state);
    all |= (state & 0x300) == 0x300 ? _PC_64 : (state & 0x300) == 0x200 ? _PC_53 : _PC_24;
    if (which == 0) return all;
    all = (all & ~which) | (wanted & which);
    state = (unsigned short)((all & _MCW_PC) == _PC_64 ? 0x300 : (all & _MCW_PC) == _PC_53 ? 0x200 : 0);
    for (pair = masks; pair->ours != 0; ++pair)
        if (all & pair->theirs) state |= pair->ours;
    __asm fldcw state
    return all;
}

/* (whether a denormal number is an error is only the other one's to say: not every processor knows that) */
unsigned int __cdecl _controlfp(unsigned int wanted, unsigned int which) { return _control87(wanted, which & ~_EM_DENORMAL); }

unsigned int __cdecl _statusfp(void) {
    unsigned short state;
    __asm fnstsw state
    return written(errors, state);
}

unsigned int __cdecl _clearfp(void) {
    const unsigned int all = _statusfp();
    __asm fnclex
    return all;
}
