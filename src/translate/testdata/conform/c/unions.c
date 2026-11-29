/* Unions: members sharing storage, type punning an int and its bytes, a tagged union, a union inside a struct. */
#include <stdio.h>

union Word {
    unsigned int whole;
    unsigned char bytes[4];
};

enum Kind { KIND_INT, KIND_REAL, KIND_CHAR };

struct Value {
    enum Kind kind;
    union {
        int i;
        double r;
        char c;
    } as;
};

static void show(struct Value v) {
    switch (v.kind) {
        case KIND_INT: printf("int %d\n", v.as.i); break;
        case KIND_REAL: printf("real %.2f\n", v.as.r); break;
        case KIND_CHAR: printf("char %c\n", v.as.c); break;
    }
}

int main(void) {
    union Word w;
    w.whole = 0x01020304u;
    printf("%d %d %d %d\n", w.bytes[0], w.bytes[1], w.bytes[2], w.bytes[3]);
    w.bytes[0] = 0xff;
    printf("%u\n", w.whole);
    printf("%d\n", (int)sizeof(union Word));
    struct Value a, b, c;
    a.kind = KIND_INT; a.as.i = 42;
    b.kind = KIND_REAL; b.as.r = 2.5;
    c.kind = KIND_CHAR; c.as.c = 'z';
    show(a);
    show(b);
    show(c);
    return 0;
}
