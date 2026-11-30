#include <stdio.h>

enum color { RED, GREEN = 5, BLUE };

static int counter;
static const int limit = 3;

static int next_id(void) {
    static int id = 100;
    return ++id;
}

static int fib(int n) { return n < 2 ? n : fib(n - 1) + fib(n - 2); }

static int gcd(int a, int b) { return b == 0 ? a : gcd(b, a % b); }

static int add(int a, int b) { return a + b; }
static int mul(int a, int b) { return a * b; }

static int apply(int (*op)(int, int), int a, int b) { return op(a, b); }

static void bump(int *p) { *p += 1; }

int main(void) {
    int first = next_id();
    int second = next_id();
    printf("%d %d %d\n", first, second, next_id());
    printf("%d %d\n", fib(15), gcd(84, 36));
    printf("%d %d\n", apply(add, 3, 4), apply(mul, 3, 4));
    enum color c = BLUE;
    printf("%d %d %d\n", RED, GREEN, c);
    int local = 10;
    bump(&local);
    bump(&local);
    printf("%d\n", local);
    for (int i = 0; i < limit; i++) counter += i;
    printf("%d\n", counter);
    int (*table[2])(int, int) = {add, mul};
    printf("%d\n", table[1](6, 7));
    return counter - 3;
}
