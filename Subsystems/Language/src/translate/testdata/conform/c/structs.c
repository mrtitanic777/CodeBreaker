/* Structs by value: copy on assignment, copy on call, return by value, nested structs, arrays inside structs, initialisers, function pointers in a struct. */
#include <stdio.h>
#include <string.h>

struct Pt { int x, y; };
struct Seg { struct Pt a, b; };
struct Buf { int n; int data[4]; };

struct Ops {
    int (*apply)(int, int);
    const char *name;
};

static int add(int a, int b) { return a + b; }
static int mul(int a, int b) { return a * b; }

static struct Pt make(int x, int y) { struct Pt p = {x, y}; return p; }
static void bump(struct Pt p) { p.x += 100; }
static void bump_ptr(struct Pt *p) { p->x += 100; }
static int length(struct Seg s) { return s.b.x - s.a.x; }

int main(void) {
    struct Pt a = make(1, 2);
    struct Pt b = a;
    b.x = 10;
    printf("%d %d\n", a.x, b.x);
    bump(a);
    printf("%d\n", a.x);
    bump_ptr(&a);
    printf("%d\n", a.x);
    struct Seg s = { {1, 1}, {9, 9} };
    struct Seg t = s;
    t.b.x = 20;
    printf("%d %d\n", length(s), length(t));
    struct Buf buf = {2, {7, 8}};
    struct Buf copy = buf;
    copy.data[0] = 70;
    printf("%d %d %d %d\n", buf.data[0], copy.data[0], buf.data[2], copy.n);
    struct Ops ops[2] = { {add, "add"}, {mul, "mul"} };
    for (int i = 0; i < 2; i++) printf("%s %d\n", ops[i].name, ops[i].apply(6, 7));
    struct Pt zero;
    memset(&zero, 0, sizeof zero);
    printf("%d %d %d\n", zero.x, zero.y, (int)sizeof(struct Pt));
    return 0;
}
