/* Globals and statics: initial values, initialisation order, a function-local static, updates from several functions, a const table, an extern-style array. */
#include <stdio.h>

int a = 5;
int b = 5 * 2;
static double ratio;
static int ready;
static int log_buf[3];
static int top;
static const int table[4] = {1, 2, 4, 8};
char label[8] = "g10";
long long limit = 1LL << 35;

static void push(int v) { log_buf[top++] = v; }

static void bump(void) {
    a++;
    b += a;
    ready = a > 5;
}

static int next_id(void) {
    static int id = 100;
    return ++id;
}

int main(void) {
    printf("%d %d %s %lld\n", a, b, label, limit);
    printf("%.1f %d %d\n", ratio, ready, top);
    bump();
    bump();
    push(a);
    push(b);
    printf("%d %d %d %d %d %d %d\n", a, b, ready, top, log_buf[0], log_buf[1], log_buf[2]);
    int i1 = next_id();
    int i2 = next_id();
    int i3 = next_id();
    printf("%d %d %d\n", i1, i2, i3);
    int s = 0;
    for (int i = 0; i < 4; i++) s += table[i];
    printf("%d\n", s);
    return 0;
}
