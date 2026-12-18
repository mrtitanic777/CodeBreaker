/* refused: a pointer and a float in printf, each in a function of its own. */
#include <stdio.h>

static int through_pointer(int *p) { return *p + 1; }

static void floating(void) { printf("%f\n", 1.5); }

int main(void) {
    int v = 4;
    printf("%d\n", through_pointer(&v));
    floating();
    return 0;
}
