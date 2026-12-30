/* switches: /AL /G2s /Oxs; /AM /G2s /Oxs; /AS /G2s /Ox; /AC /G3s /Ox; /AL /G2s /Od; /AS /G0s /Od; /AS /G0s /Os; /AL /G2s /Gc /Ox; /AL /G2s /Gr /Ox; /AS /G2s /Gr /Od; /ALw /G2s /Oxs; /AL /G2s /Osh */
// An object that keeps its own address is made where the function called has it.
extern "C" unsigned _cdecl results[40];
unsigned _cdecl results[40];

int made, gone, moved;
struct M {
    int k; M* me;
    M(int i) { k = i; me = this; made++; }
    M(const M& o) { k = o.k; me = this; made++; }
    ~M() { gone++; if (me != this) moved++; }
    int ok() const { return me == this; }
};
struct Big {
    char pad[21]; char c; Big* me;
    Big(int i) { c = (char)i; me = this; }
    Big(const Big& o) { c = o.c; me = this; }
};
struct Tiny { char c; Tiny(char i) { c = i; } ~Tiny() { gone += c; } };
struct Odd { char c[3]; Odd(int i) { c[0] = (char)i; c[1] = (char)(i + 1); c[2] = (char)(i + 2); } Odd(const Odd& o) { c[0] = o.c[2]; c[1] = o.c[1]; c[2] = o.c[0]; } };

int one(M m) { return m.k * 10 + m.ok(); }
int first(M m, int a, long b) { return m.ok() + a + (int)b; }
int middle(int a, M m, long b) { return m.ok() + a * 10 + (int)b; }
int last(int a, long b, M m) { return m.ok() + a * 100 + (int)b; }
int two(M x, int n, M y) { return x.ok() + y.ok() * 2 + n * 4 + x.k * 16 + y.k * 256; }
int big(Big b, int x) { return (b.me == &b) + b.c * 2 + x; }
int tiny(Tiny a, int x, Tiny b) { return a.c + x * 16 + b.c * 256; }
int odd(int x, Odd a) { return a.c[0] + a.c[1] * 16 + a.c[2] * 256 + x; }
int __pascal popped(int a, M m, int b) { return m.ok() + a * 16 + b * 256; }
int real(M m, double d) { return m.ok() + (int)d; }
M give(M m) { return M(m.k + 1); }
struct S {
    int z;
    int f(M m, int x) { return m.ok() + x + z; }
    virtual int v(int x, M m) { return m.ok() + x + z; }
};
int again(M m, int n) { return n == 0 ? m.k : m.ok() + again(m, n - 1); }

extern "C" void _far _cdecl start(void) {
    M a(1);
    S s; S* p = &s; s.z = 100;
    int (*through)(M) = one;
    int (S::*member)(M, int) = &S::f;
    Big b(3);
    int i, sum = 0;
    results[0] = one(a);
    results[1] = one(M(2));
    results[2] = one(3);
    results[3] = first(a, 4, 5L);
    results[4] = middle(4, a, 6L);
    results[5] = last(4, 7L, a);
    results[6] = two(a, 3, M(2));
    results[7] = two(M(one(5) - 48), one(6) - 60, one(M(one(7) - 70)) - 6);
    results[8] = big(b, 100);
    results[9] = big(4, 200);
    results[10] = tiny('\1', 2, '\3');
    results[11] = odd(4096, Odd(2));
    Odd o(5);
    results[12] = odd(0, o);
    results[13] = popped(1, a, 2);
    results[14] = s.f(a, 7);
    results[15] = p->v(8, 4);
    results[16] = through(a);
    results[17] = (p->*member)(a, 9);
    results[18] = one(give(give(a)));
    results[19] = two(give(2), one(a), give(M(3)));
    for (i = 0; i < 4; i++) sum += one(i & 1 ? a : M(i + 8)) * (i + 1);
    results[20] = sum;
    results[21] = one(a) + one(a) * 2;
    results[22] = again(a, 5);
    for (i = 0; i < 5 && one(i) < 31; i++) sum -= two(i, i, a);
    results[23] = sum;
    results[24] = i;
    results[25] = real(a, sum + 0.5);
    results[26] = moved;
    results[27] = made - gone;
}
