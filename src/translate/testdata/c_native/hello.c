#include <stdio.h>

static int square(int n) { return n * n; }

int main(void) {
    int total = 0;
    for (int i = 1; i <= 5; i++) {
        total += square(i);
        printf("%d squared is %d\n", i, square(i));
    }
    printf("total %d\n", total);
    puts("done");
    return 0;
}
