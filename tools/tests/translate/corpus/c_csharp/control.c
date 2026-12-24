/* control: loops, branches, switch, recursion, arrays, comparisons used as numbers. */
#include <stdio.h>

static int fib(int n) {
    if (n < 2) return n;
    return fib(n - 1) + fib(n - 2);
}

static int code(int k) {
    switch (k) {
    case 1: return 10;
    case 2:
    case 3: return 20;
    default: return -1;
    }
}

int total;

int main(void) {
    int i, sum = 0;
    for (i = 0; i < 10; i++) {
        if (i % 2 == 0) continue;
        if (i > 7) break;
        sum += i;
    }
    printf("sum=%d\n", sum);
    int n = 0;
    while (n < 100) n = n * 2 + 1;
    do { n -= 30; } while (n > 0);
    printf("n=%d\n", n);
    for (i = 0; i < 8; i++) printf("%d ", fib(i));
    printf("\n");
    printf("%d %d %d\n", code(1), code(3), code(9));
    int squares[6];
    for (i = 0; i < 6; i++) squares[i] = i * i;
    int acc = 0;
    for (i = 0; i < 6; i++) acc += squares[i];
    printf("acc=%d\n", acc);
    int flag = (sum > 5) && (n < 0);
    int less = sum < 3;
    printf("%d %d %d\n", flag, less, !flag);
    total = flag + less + (sum == 16);
    printf("total=%d\n", total);
    return 0;
}
