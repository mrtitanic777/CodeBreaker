/* switches: /AMu /G2s /Oxs; /AMu /G3s /Ox; /ASu /G2s /Oxs; /ALu /G2s /Oxs */
/* records_given_back.c for a stack outside DGROUP, but for a member taken from what a pascal function gives: Microsoft reads that from DGROUP. */
struct s1 { char a; }; struct s2 { int a; }; struct s3 { char a[3]; }; struct s4 { int a, b; }; struct s6 { int a, b, c; }; struct big { int a[20]; long l; };
unsigned results[80];
int n;
struct s1 g1 = { 11 }; struct s2 g2 = { 222 }; struct s3 g3 = { { 1, 2, 3 } }; struct s4 g4 = { 44, 45 }; struct s6 g6 = { 6, 66, 666 }, h6;
struct big gb = { { 1, 2, 3, 4, 5 }, 70000L };
void put(unsigned v) { results[n++] = v; }
struct s1 f1(int x) { struct s1 r; r.a = (char)(g1.a + x); return r; }
struct s2 f2(int x) { struct s2 r; r = g2; r.a += x; return r; }
struct s3 f3(int x) { g3.a[1] = (char)x; return g3; }
struct s4 f4(int x) { struct s4 r; r.a = x; r.b = g4.b; return r; }
struct s6 f6(int x) { struct s6 r; r = g6; r.b = x; return r; }
struct big fb(int x) { struct big r; r = gb; r.a[19] = x; r.l += x; return r; }
struct s1 _pascal p1(int x, int y) { struct s1 r; r.a = (char)(x - y); return r; }
struct s4 _pascal p4(int x, int y) { struct s4 r; r.a = x; r.b = y; return r; }
struct s6 _pascal p6(int x, int y) { struct s6 r; r = g6; r.a = x; r.c = y; return r; }
struct s4 _fastcall q4(int x, int y) { struct s4 r; r.a = y; r.b = x; return r; }
struct s6 _fastcall q6(int x, int y) { struct s6 r; r = g6; r.a = x * 2; r.c = y; return r; }
struct s6 (*way)(int) = f6;
int sum6(struct s6 a, int k) { return a.a + a.b + a.c + k; }
int sum1(struct s1 a, struct s2 b, struct s3 c, struct s4 d) { return a.a + b.a + c.a[0] + c.a[1] + c.a[2] + d.a + d.b; }
long sumb(struct big b) { int i; long s = b.l; for (i = 0; i < 20; ++i) s += b.a[i]; return s; }
struct s6 pick(int x) { return x ? g6 : f6(9); }
struct s6 deep(int x) { if (x == 0) return g6; h6 = deep(x - 1); h6.a += x; return h6; }
void _far start(void)
{
    struct s1 a1; struct s2 a2; struct s3 a3; struct s4 a4, b4, c4; struct s6 a6, b6, c6; struct big ab;
    a1 = f1(4); put(a1.a); a2 = f2(5); put(a2.a); a3 = f3(77); put(a3.a[0]); put(a3.a[1]); put(a3.a[2]); a4 = f4(8); put(a4.a); put(a4.b);
    a6 = f6(9); put(a6.a); put(a6.b); put(a6.c); ab = fb(10); put(ab.a[4]); put(ab.a[19]); put((unsigned)ab.l); put((unsigned)(ab.l >> 16));
    a1 = p1(30, 9); put(a1.a); a4 = p4(12, 13); put(a4.a); put(a4.b); a6 = p6(14, 15); put(a6.a); put(a6.b); put(a6.c);
    a4 = q4(16, 17); put(a4.a); put(a4.b); a6 = q6(18, 19); put(a6.a); put(a6.b); put(a6.c);
    put(f6(20).b); put(f4(25).a); put(p1(26, 1).a); put(f3(27).a[1]); put(fb(28).a[19]);
    a6 = way(29); put(a6.b); put((*way)(30).b);
    put(sum6(f6(31), 1)); put(sum6(p6(32, 33), f6(34).b)); put(sum1(f1(1), f2(2), f3(3), f4(4))); put((unsigned)sumb(fb(35)));
    c6 = b6 = a6 = p6(36, 37); put(sum6(c6, 0)); put(sum6(b6, 1)); c4 = b4 = f4(38); put(c4.a); put(b4.b);
    a6 = pick(0); put(a6.b); a6 = pick(1); put(a6.b);
    a6 = n ? b6 : g6; put(a6.a); a6 = n == 0 ? b6 : g6; put(a6.a); put((n ? g6 : b6).c); put((a6 = b6).a); put((++n, b6).c);
    a6 = deep(4); put(a6.a);
}
