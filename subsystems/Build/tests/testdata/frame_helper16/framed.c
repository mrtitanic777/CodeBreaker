/* Functions whose frame a routine makes (/NH), or, without that switch, the compiler: they have to do the same. WAY: _near or _far; NAME: their names' beginning. */
#define JOIN2(a, b) a##b
#define JOIN(a, b) JOIN2(a, b)
#define F(name) JOIN(NAME, name)

int sprintf(char *, const char *, ...);
struct pair { int a; long b; char c[3]; };
extern int seen;

int WAY _cdecl F(digits)(int a, int b, int c) { return a * 100 + b * 10 + c; }

static int WAY _pascal F(fib)(int n) { return n < 2 ? n : F(fib)(n - 1) + F(fib)(n - 2); }

long WAY _pascal F(mix)(long a, int n)
{
    char text[10];
    long t = a;
    int i;
    for (i = 0; i < n; i++) {
        text[i % 10] = (char)(i + (int)a);
        t += text[i % 10] * i;
    }
    return t;
}

/* several ways out, one of them from inside a call's arguments */
int WAY _pascal F(ways)(int what, int *to)
{
    register int i = what * 3, k = what + 7;
    if (what < 0) return -1;
    switch (what) {
    case 0: *to = 5; return 10;
    case 1: *to = k; return F(digits)(i, k, F(fib)(6));
    case 2: seen = i; break;
    case 3: *to = F(ways)(F(ways)(1, to) % 3, to); return *to + k;
    default: while (i > 20) i -= k; return i;
    }
    return F(fib)(k);
}

int WAY _cdecl F(record)(int n, char *text)
{
    struct pair p, q;
    p.a = n;
    p.b = n * 1000L;
    p.c[0] = p.c[1] = p.c[2] = 'a';
    q = p;
    q.c[1] = 'z';
    return sprintf(text, "%d %ld %.3s %d", q.a, q.b, q.c, F(digits)(1, 2, 3));
}

void WAY _pascal F(nothing)(void) { seen++; }

/* the most there may be: 255 words of variables */
int WAY _pascal F(large)(int n)
{
    int all[LARGE], i, sum = 0;
    for (i = 0; i < LARGE; i++) all[i] = n + i;
    for (i = 0; i < LARGE; i += 50) sum += all[i];
    return sum;
}

/* something is left on the stack */
int WAY _pascal F(left)(int a)
{
#ifdef HELPED
    __asm push a
    __asm push a
#endif
    return a + 1;
}
