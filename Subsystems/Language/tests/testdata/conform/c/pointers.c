/* Raw pointers and pointer arithmetic: walking an array, pointer difference, a pointer to a pointer, writing through a pointer, swapping, a pointer into a struct. */
#include <stdio.h>

struct Pair { int a; int b; };

static void swap(int *x, int *y) { int t = *x; *x = *y; *y = t; }

static int sum(const int *p, int n) {
    int t = 0;
    const int *end = p + n;
    while (p < end) t += *p++;
    return t;
}

static void set(int **pp, int *target) { *pp = target; }

int main(void) {
    int a[6] = {10, 20, 30, 40, 50, 60};
    int *p = a;
    printf("%d %d %d\n", *p, *(p + 2), p[5]);
    p += 3;
    printf("%d %d\n", *p, (int)(p - a));
    *p = 99;
    printf("%d\n", a[3]);
    printf("%d\n", sum(a, 6));
    int x = 1, y = 2;
    swap(&x, &y);
    printf("%d %d\n", x, y);
    int *q = &x;
    int **pq = &q;
    **pq = 7;
    set(pq, &y);
    printf("%d %d %d\n", x, *q, **pq);
    struct Pair pr = {3, 4};
    int *pb = &pr.b;
    *pb += 10;
    printf("%d %d\n", pr.a, pr.b);
    struct Pair *pp = &pr;
    pp->a = 5;
    printf("%d\n", pr.a + pp->b);
    char text[] = "pointer";
    char *c = text;
    int len = 0;
    while (*c++) len++;
    printf("%d %c\n", len, text[len - 1]);
    return 0;
}
