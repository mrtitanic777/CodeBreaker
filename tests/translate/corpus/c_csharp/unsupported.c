/* unsupported: a floating-point printf, a function pointer and a goto, each in a function of its own. */
#include <stdio.h>

static int twice(int n) { return n * 2; }

static int through_pointer(int n) {
    int (*f)(int) = twice;
    return f(n);
}

static void floating(void) { printf("%f\n", 1.5); }

static int jumping(int n) {
    if (n > 0) goto done;
    n = 1;
done:
    return n;
}

int main(void) {
    printf("%d\n", through_pointer(4) + jumping(0));
    floating();
    return 0;
}
