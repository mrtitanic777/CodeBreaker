/* What the compiler calls for: whole numbers of 64 bits, whole numbers from ones with a point, and room on the stack. */
#include <malloc.h>
#include <stdio.h>
#include <string.h>

typedef __int64 big;
typedef unsigned __int64 ubig;

static unsigned long seed = 5;
static unsigned long chance(void) {
    seed = seed * 1103515245 + 12345;
    return seed >> 8;
}
static ubig big_chance(void) {
    ubig all = chance();
    all = all << 22 ^ chance();
    all = all << 22 ^ chance();
    return all >> (int)(chance() % 64);
}

/* One number for many results. */
static unsigned long sum;
static void count(ubig value) { sum = (sum << 5 | sum >> 27) ^ (unsigned long)value ^ (unsigned long)(value >> 32) * 7; }
static void show(ubig value) { printf(" %08lx%08lx", (unsigned long)(value >> 32), (unsigned long)value); count(value); }

static void both(ubig a, ubig b, int shown) {
    ubig r[5];
    int i;
    r[0] = a * b, r[1] = a / b, r[2] = a % b, r[3] = (ubig)((big)a / (big)b), r[4] = (ubig)((big)a % (big)b);
    for (i = 0; i < 5; ++i)
        if (shown) show(r[i]);
        else count(r[i]);
    if (shown) printf("\n");
}

static int deep(int pages) {
    volatile char room[9000];
    memset((char *)room, pages, sizeof room);
    return room[0] + room[8999] + (pages > 1 ? deep(pages - 1) : 0);
}

int main(void) {
    static const unsigned long halves[] = {0, 1, 2, 10, 0x7fffffff, 0x80000000, 0x80000001, 0xffffffff};
    static const double numbers[] = {0, 0.5, -0.5, 0.999999, -0.999999, 1.5, 2.5, -2.5, 2147483647.0, -2147483648.0, 2147483648.0, 4294967295.0, 4294967295.9, 1e15, -1e15, 9.2e18, -9.2e18};
    int i, k, n;
    for (i = 0; i < 64; i += 3)
        for (k = 1; k < 64; k += 5) {
            const ubig a = (ubig)halves[i / 8] << 32 | halves[i % 8], b = (ubig)halves[k / 8] << 32 | halves[k % 8];
            if (b == 0 || (a == (ubig)1 << 63 && b + 1 == 0)) continue;
            both(a, b, 1);
        }
    for (i = 0; i < 100000; ++i) {
        const ubig a = big_chance(), b = big_chance();
        if (b != 0) both(i & 1 ? 0 - a : a, i & 2 ? 0 - b : b, 0);
    }
    printf("%08lx\n", sum);
    for (n = 0; n < 64; ++n) {
        const ubig a = ((ubig)0x89abcdef << 32) + 0x92345678;
        printf("%d:", n);
        show(a << n), show(a >> n), show((ubig)((big)a >> n)), show((ubig)((big)(a >> 1) >> n));
        printf("\n");
    }
    for (i = 0; i < (int)(sizeof numbers / sizeof numbers[0]); ++i) {
        const double v = numbers[i];
        printf("%d %u %d", (int)v, (unsigned)(v < 0 ? 0 : v), (short)(int)v);
        show((ubig)(big)v);
        printf("\n");
    }
    {
        double back = 0;
        for (i = 0; i < 1000; ++i) {
            back += (double)(big)big_chance();
            back -= (double)(long)chance() * 3;
        }
        printf("%.17g\n", back);
    }
    printf("%d\n", deep(60));
    for (n = 1; n < 200000; n = n * 3 + 1) {
        char *room = _alloca(n);
        memset(room, n & 127, n);
        k = room[0] + room[n - 1];
        printf("%d ", k);
    }
    printf("\n");
    return 0;
}
