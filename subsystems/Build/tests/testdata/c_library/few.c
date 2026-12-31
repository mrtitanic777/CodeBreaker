/* A few things of 32 bits that stand alone: _p_overlay, _charmax, _heapused, _disable and _enable. */
#include <dos.h>
#include <errno.h>
#include <excpt.h>
#include <limits.h>
#include <locale.h>
#include <malloc.h>
#include <process.h>
#include <stdio.h>
#include <stdlib.h>

extern int _p_overlay, _charmax;        /* (the headers have the second only with /J) */

int main(void) {
    size_t used = 0, committed = 0, used_then = 0, committed_then = 0, all;
    const struct lconv *const country = localeconv();
    void *block;
    printf("%d %d %d %d\n", _p_overlay, _charmax, (unsigned char)country->int_frac_digits, (unsigned char)country->n_sign_posn);

    block = malloc(10000);
    all = _heapused(&used, &committed);
    printf("%d %d %d", used >= 10000, used <= committed, committed <= all);
    free(block);
    block = malloc(30000);
    _heapused(&used_then, &committed_then);
    printf(" %d", used_then - used >= 20000 && used_then - used < 20100);
    free(block);
    _heapused(&used_then, 0);
    printf(" %d %d\n", used - used_then >= 10000 && used - used_then < 10100, _heapused(0, 0) >= committed);

    /* Windows NT lets no program do this. */
    __try {
        _disable();
        printf("off\n");
    } __except (GetExceptionCode() == 0xC0000096UL) {
        printf("_disable is not allowed\n");
    }
    __try {
        _enable();
        printf("on\n");
    } __except (GetExceptionCode() == 0xC0000096UL) {
        printf("_enable is not allowed\n");
    }
    return 0;
}
