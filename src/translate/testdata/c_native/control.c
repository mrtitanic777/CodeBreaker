#include <stdio.h>

static const char *kind(int n) {
    switch (n) {
    case 0:
        return "zero";
    case 1:
    case 2:
        return "small";
    default:
        break;
    }
    return "large";
}

static int fall(int n) {
    int r = 0;
    switch (n) {
    case 1:
        r += 1;
    case 2:
        r += 10;
        break;
    case 3:
        r += 100;
    default:
        r += 1000;
    }
    return r;
}

static int collatz(int n) {
    int steps = 0;
    do {
        if (n % 2 == 0) {
            n /= 2;
        } else {
            n = 3 * n + 1;
        }
        steps++;
        if (steps > 1000) continue;
    } while (n != 1);
    return steps;
}

static int find(int target) {
    int found = -1;
    for (int i = 0; i < 10; i++) {
        for (int j = 0; j < 10; j++) {
            if (i * j == target) {
                found = i * 10 + j;
                goto done;
            }
        }
    }
done:
    return found;
}

int main(void) {
    for (int i = 0; i < 4; i++) printf("%d %s\n", i, kind(i));
    for (int i = 0; i <= 4; i++) printf("fall %d = %d\n", i, fall(i));
    printf("collatz %d\n", collatz(27));
    printf("find %d %d\n", find(42), find(97));
    int n = 0, odd = 0;
    while (n < 20) {
        n++;
        if (n % 2 == 0) continue;
        if (n > 15) break;
        odd += n;
    }
    printf("%d %d\n", n, odd);
    int a, b;
    a = b = 5;
    int c = a++ + ++b;
    printf("%d %d %d\n", a, b, c);
    printf("%d\n", a > 3 ? (b > 3 ? 1 : 2) : 3);
    return 0;
}
