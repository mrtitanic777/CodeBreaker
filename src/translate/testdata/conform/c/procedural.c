/* Procedural code: static functions and variables, recursion, while/for/do loops with break, if/else chains, a switch without fall-through, 32 and 64-bit integers, && and ||. */
#include <stdio.h>

static int counter = 5;
static long long total = 0;

static int gcd(int a, int b) {
    while (b != 0) {
        int t = a % b;
        a = b;
        b = t;
    }
    return a;
}

static int fib(int n) { return n < 2 ? n : fib(n - 1) + fib(n - 2); }
static long long fact(int n) { return n <= 1 ? 1 : n * fact(n - 1); }

static int collatz(int n) {
    int steps = 0;
    while (n != 1) {
        if (n % 2 == 0) n = n / 2;
        else n = 3 * n + 1;
        steps++;
    }
    return steps;
}

static int classify(int n) {
    switch (n) {
    case 0: return 10;
    case 1:
    case 2: return 20;
    case 3: return 30;
    default: return 40;
    }
}

static int is_prime(int n) {
    if (n < 2) return 0;
    for (int i = 2; i * i <= n; i++)
        if (n % i == 0) return 0;
    return 1;
}

static int digits(int n) {
    int count = 0;
    do {
        count++;
        n /= 10;
    } while (n > 0);
    return count;
}

static void bump(int by) {
    counter += by;
    total += counter;
}

int main(void) {
    printf("gcd=%d fib=%d fact=%lld\n", gcd(84, 36), fib(15), fact(20));
    printf("collatz(27)=%d\n", collatz(27));
    for (int i = 0; i < 5; i++) printf("%d ", classify(i));
    printf("\n");
    int primes = 0;
    for (int n = 1; n <= 50; n++)
        if (is_prime(n)) primes++;
    printf("primes=%d digits=%d %d\n", primes, digits(0), digits(98765));
    for (int i = 1; i <= 4; i++) bump(i);
    printf("counter=%d total=%lld\n", counter, total);
    int k = 0;
    while (1) {
        k += 7;
        if (k > 40 && k % 2 == 0 || k > 100) break;
    }
    printf("k=%d\n", k);
    return 0;
}
