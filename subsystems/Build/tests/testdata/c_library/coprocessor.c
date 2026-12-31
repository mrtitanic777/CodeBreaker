/* Every instruction of the coprocessor, with numbers of every kind, with 24, 53 and 64 bits, rounded in every way: the result, and what the status word says.
   Then the functions, as doubles. The results were recorded from a processor (the same source, as a program of 32 bits): the emulator has to give the same. */
#include <stdio.h>
#include <string.h>
typedef unsigned short word16;
typedef struct { word16 w[5]; } ten;
static unsigned long seed = 4711;
static word16 next(void) { seed = seed * 1103515245UL + 12345; return (word16)(seed >> 16); }
static ten p, q, r, s; static word16 cw, sw, cw0; static float f; static double d; static short i2; static long i4; static word16 i8[4]; static ten bcd;
static const ten special[] = {{0,0,0,0,0},{0,0,0,0,0x8000},{0,0,0,0x8000,0x3fff},{0,0,0,0x8000,0xbfff},{0,0,0,0x8000,0x7fff},{0,0,0,0x8000,0xffff},{0,0,0,0xc000,0x7fff},{1,0,0,0xc000,0xffff},
 {0xffff,0xffff,0xffff,0xffff,0x7ffe},{0,0,0,0x8000,1},{1,0,0,0x8000,0x3fff},{0xffff,0xffff,0xffff,0xffff,0x3ffe},{0,0,0,0xa000,0x4002},{0,0,0,0x8000,0x3ffe},{0,0,0,0xc000,0x4000},{0xffff,0xffff,0xffff,0xffff,0x403e},{0xffff,0xffff,0xffff,0xffff,0x403d}};
#define COMMA ,
#define SPECIAL (sizeof(special) / sizeof(special[0]))
static void number(ten *t) {
    int k = next() % 8, i;
    if (k == 0) { *t = special[next() % SPECIAL]; return; }
    for (i = 0; i < 4; ++i) t->w[i] = next();
    if (k == 1) t->w[0] = t->w[1] = 0;
    if (k == 2) t->w[0] &= 0xf800;
    if (k == 6) t->w[0] = t->w[1] = t->w[2] = 0xffff;
    t->w[3] |= 0x8000;
    { word16 sign = (word16)(next() & 0x8000); unsigned long e = next(); t->w[4] = (word16)(sign | (0x3fff + (k == 3 ? (int)(e % 2200) - 1100 : k == 4 ? (int)(e % 32000) - 16000 : k == 7 ? (int)(e % 300) - 150 : (int)(e % 80) - 10))); }
}
static void hex(const ten *t) { printf(" %04x %04x%04x%04x%04x", t->w[4], t->w[3], t->w[2], t->w[1], t->w[0]); }
static void show(const char *what, const ten *t) { printf(" %s", what); hex(t); printf(" %04x\n", sw & 0x7d3f); }

#define OP2(name, code) memset(&r, 0xcc, 10); __asm { fclex } __asm { fldcw cw } __asm { fld tbyte ptr q } __asm { fld tbyte ptr p } __asm { code } __asm { fstsw sw } __asm { fstp tbyte ptr r } __asm { fstp st(0) } __asm { fwait } show(name, &r);
#define OP1(name, code) memset(&r, 0xcc, 10); __asm { fclex } __asm { fldcw cw } __asm { fld tbyte ptr p } __asm { code } __asm { fstsw sw } __asm { fstp tbyte ptr r } __asm { fwait } show(name, &r);
#define FROM(name, code) __asm { fclex } __asm { fldcw cw } __asm { code } __asm { fstsw sw } __asm { fstp tbyte ptr r } __asm { fwait } show(name, &r);
#define TO(name, code, from) memset(&s, 0xcc, 10); __asm { fclex } __asm { fldcw cw } __asm { fld tbyte ptr p } __asm { code } __asm { fstsw sw } __asm { fwait } memcpy(&s, &from, sizeof(from)); show(name, &s);
static double got, got2;
static void random(ten *t, int low, int high, int sign) { int i; for (i = 0; i < 4; ++i) t->w[i] = next(); t->w[3] |= 0x8000; i = low + (int)((unsigned long)next() % (unsigned)(high - low + 1)); t->w[4] = (word16)(0x3fff + i); if (sign && (next() & 1)) t->w[4] |= 0x8000; }
static void doubles(const char *what) { unsigned short g[8]; memcpy(g, &got, 8); memcpy(g + 4, &got2, 8); printf("%s %04x%04x%04x%04x %04x%04x%04x%04x\n", what, g[3], g[2], g[1], g[0], g[7], g[6], g[5], g[4]); }
#define ONE(name, code) got2 = 0; __asm { fclex } __asm { fld tbyte ptr p } __asm { code } __asm { fstsw sw } __asm { fstp got } __asm { fwait } doubles(name);
#define ONE2(name, code) __asm { fclex } __asm { fld tbyte ptr p } __asm { code } __asm { fstsw sw } __asm { fstp got } __asm { fstp got2 } __asm { fwait } doubles(name);
#define TWO(name, code) got2 = 0; __asm { fclex } __asm { fld tbyte ptr q } __asm { fld tbyte ptr p } __asm { code } __asm { fstsw sw } __asm { fstp got } __asm { fwait } doubles(name);
#define TWO2(name, code) __asm { fclex } __asm { fld tbyte ptr q } __asm { fld tbyte ptr p } __asm { code } __asm { fstsw sw } __asm { fstp got } __asm { fstp got2 } __asm { fwait } doubles(name);
#define CONSTANT(name, code) got2 = 0; __asm { code } __asm { fstsw sw } __asm { fstp got } __asm { fwait } doubles(name);
static void functions(void) {
    int n, i;
    CONSTANT("1  ", fld1) CONSTANT("l2t", fldl2t) CONSTANT("l2e", fldl2e) CONSTANT("pi ", fldpi) CONSTANT("lg2", fldlg2) CONSTANT("ln2", fldln2) CONSTANT("0  ", fldz)
    for (n = 0; n < 30; ++n) {
        random(&p, n % 3 ? -6 : -60, -1, 0); if (p.w[4] == 0x3ffe && p.w[3] >= 0xc90f) p.w[3] = 0x8000 | (p.w[3] & 0x3fff);
        ONE2("tan", fptan)
        random(&p, n % 3 ? -6 : -60, -2, 0); ONE("2x1", f2xm1)
        random(&q, -30, 30, 1); random(&p, n % 3 ? -2 : -1000, n % 3 ? 2 : 1000, 0); TWO("l2x", fyl2x)
        for (i = 1; i < 4; ++i) p.w[i] = 0; p.w[3] = 0x8000; p.w[4] = 0x3fff; if (n & 1) p.w[n % 3] |= next() & 0xff; else { p.w[0] = p.w[1] = p.w[2] = p.w[3] = 0xffff; p.w[4] = 0x3ffe; p.w[n % 3] ^= next() & 0xfff; } TWO("l2n", fyl2x)
        random(&p, n % 3 ? -5 : -60, -3, 1); TWO("lp1", fyl2xp1)
        random(&p, -3, 3, 0); random(&q, n % 3 ? -4 : -40, -1, 0); q.w[4] = (word16)(q.w[4] + p.w[4] - 0x3fff); TWO("atn", fpatan)
        random(&p, -20, 20, 1); random(&q, -3, 13, 1); TWO2("scl", fscale)
        ONE2("xtr", fxtract)
        random(&q, -200, 200, 1); random(&p, -200, 200, 1); TWO2("rem", fprem)
        TWO2("rm2", fprem)
    }
}
int main(void) {
    int n, m; long k;
    __asm { fstcw cw0 } __asm { fwait }
    for (n = 0; n < 30; ++n) {
        m = next() % 3; cw = (word16)(0x103f | (m == 1 ? 0x200 : m == 2 ? 0 : 0x300)); cw |= (word16)(next() % 4 << 10);
        number(&p); number(&q);
        if (n % 16 == 7) { p.w[4] = (word16)((p.w[4] & 0x8000) | (next() & 1 ? 0x7ff0 + next() % 15 : 1 + next() % 40)); q.w[4] = (word16)((q.w[4] & 0x8000) | (next() & 1 ? 0x7ff0 + next() % 15 : 1 + next() % 40)); p.w[3] |= 0x8000; q.w[3] |= 0x8000; }
        else if (next() % 4 == 0) { q = p; q.w[0] ^= next() % 4; if (next() & 1) q.w[4] ^= 0x8000; if (next() & 1) q.w[4] = (word16)(q.w[4] + next() % 70); if ((q.w[4] & 0x7fff) == 0x7fff || (q.w[4] & 0x7fff) == 0 || !(q.w[3] & 0x8000)) q = special[2]; }
        printf("%d cw %04x", n, cw); hex(&p); hex(&q); printf("\n");
        OP2("add", fadd st COMMA st(1)) OP2("sub", fsub st COMMA st(1)) OP2("sbr", fsubr st COMMA st(1)) OP2("mul", fmul st COMMA st(1)) OP2("div", fdiv st COMMA st(1)) OP2("dvr", fdivr st COMMA st(1))
        OP2("com", fcom st(1)) OP2("rem", fprem) OP2("xch", fxch st(1))
        OP1("sqr", fsqrt) OP1("rnd", frndint) OP1("chs", fchs) OP1("abs", fabs) OP1("tst", ftst) OP1("xam", fxam)
        TO("s4 ", fstp dword ptr f, f) TO("s8 ", fstp qword ptr d, d) TO("i2 ", fistp word ptr i2, i2) TO("i4 ", fistp dword ptr i4, i4) TO("i8 ", fistp qword ptr i8, i8) TO("bcd", fbstp tbyte ptr bcd, bcd)
        memcpy(&f, &p, 4); memcpy(&d, &p, 8); memcpy(i8, &p, 8); memcpy(&i4, &p, 4); memcpy(&i2, &p, 2); if (n % 5 == 0) { memcpy(&f, &p.w[3], 4); if (n % 3 == 0) memset((char *)&d + 6, 0, 2); }
        for (m = 0; m < 10; ++m) ((unsigned char *)&bcd)[m] = (unsigned char)(m == 9 ? next() & 0x80 : (n + m * 3) % 10 << 4 | next() % 10);
        FROM("l4 ", fld dword ptr f) FROM("l8 ", fld qword ptr d) FROM("j2 ", fild word ptr i2) FROM("j4 ", fild dword ptr i4) FROM("j8 ", fild qword ptr i8) FROM("dec", fbld tbyte ptr bcd)
        cw = cw0; __asm { fclex } __asm { fldcw cw }
    }
    functions();
    return 0;
}
