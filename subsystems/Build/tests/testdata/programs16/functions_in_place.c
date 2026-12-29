/* switches: /AS /G2s /Ox; /AM /G2s /Oxs; /AL /G3s /Oxs; /AC /G2s /Ox; /AH /G2s /Oxs; /AT /G2s /Oxs; /AM /G2s /Oxsb2; /AL /G0s /Oxb2; /AS /G2s /Oxb0; /AM /G2s /Od */
/* Functions put in the place of their calls: what they do with their parameters, their variables, their jumps, and where the calls stand. */
unsigned results[160]; int n; void _far put(unsigned v) { results[n++] = v; }
struct place { int x, y; char t[6]; };
int order, g = 3;
int noted(int a) { order = order * 10 + a; return a; }
__inline int twice(int a) { return a + a; }
__inline int three(int a, int b, int c) { return a * 100 + b * 10 + c; }
__inline int changed(int a) { a++; a *= 2; return a; }
__inline void store(int *p, int v) { *p = v; }
__inline int through(int a) { store(&a, a + 5); return a; }
__inline int loop(int a) { int s = 0, i; for (i = 0; i < a; i++) { if (i == 3) continue; if (i == 7) break; s += i; } return s; }
__inline int many(int a) { if (a < 0) return -1; if (a == 0) return 0; switch (a) { case 1: return 10; case 2: a += 5; case 3: a++; break; default: goto far_; } return a; far_: return 77; }
__inline int counts(int a) { static int all = 5; all += a; return all; }
__inline struct place made(int a) { struct place s; s.x = a; s.y = a + 1; s.t[0] = 'a'; s.t[1] = (char)(a + 'b'); return s; }
__inline int sum(struct place s) { s.x++; return s.x + s.y + s.t[1]; }
__inline char narrow(int a) { return (char)a; }
__inline unsigned char byte(unsigned char a) { return (unsigned char)(a + 1); }
__inline long longs(long a, int b) { long r = a; while (b--) r = r * 3 + 1; return r; }
__inline void choice(int a) { if (a) { noted(a); return; } noted(9); }
__inline int inner(int a) { return loop(a) + many(a); }
__inline int deep(int a) { return inner(a) + inner(a + 1); }
__inline int factorial(int a) { return a < 2 ? 1 : a * factorial(a - 1); }
#pragma inline_recursion(on)
#pragma inline_depth(4)
__inline int again(int a) { return a < 2 ? 1 : a * again(a - 1); }
#pragma inline_depth()
#pragma inline_recursion(off)
#pragma auto_inline(off)
static int never(int a) { return a ^ 21; }
#pragma auto_inline(on)
static int small(int a) { return a ^ 42; }
__inline int count(int *p) { return ++*p; }
__inline int listed(int a) { int t[4]; t[0] = 1; t[1] = 2; t[2] = 3; t[3] = a; return t[a & 3] + t[1]; }
__inline int behind(int a) { int k = 0; do { k += a; if (k == 6) continue; k++; } while (loop(k) < 12 && k < 50); return k; }
__inline int _far pascal far_pascal(int a, int b) { return a * 7 - b; }
__inline int _fastcall quick(int a, int b, int c) { return a - b * c; }
__inline int _far *moved(int _far *p, int by) { return p + by; }
void _far start(void)
{
    int i, k = 4, r, a, b, c[2]; struct place s; int (*q)(int) = twice; unsigned char u = 200; long l;
    put(twice(k)); put(twice(k++)); put(k); r = three(1, noted(2), 3); put(r); put(order);
    put(changed(k)); put(k); put(through(k)); put(k);
    for (i = -1; i < 9; i++) { put(loop(i)); put(many(i)); put(counts(i)); }
    s = made(7); put(s.x); put(s.y); put(s.t[1]); put(sum(s)); put(s.x); put(sum(made(2)));
    put(narrow(u + 100)); put(byte(255)); l = longs(5, 9); put((unsigned)l); put((unsigned)(l >> 16));
    order = 0; choice(1); choice(0); choice(k); put(order);
    for (i = 0; loop(i) < 12 && i < 20; i++) ; put(i);
    i = r = 0; while (deep(i) != 3 && i < 9) { i++; if (i == 4) continue; r += i; } put(i); put(r);
    put(factorial(6)); put(again(7)); put(never(k)); put(small(k)); put(q(8)); put((*twice)(k));
    i = 0; r = count(&i) && count(&i) > 5 || count(&i); put(r); put(i);
    r = k > 3 ? loop(k) : many(k); r += k < 3 ? loop(k) : many(k); put(r);
    r = 0; for (i = 0; i < 5; r += loop(i + 4), i++) { if (i == 2) continue; r += 100; } put(r);
    put(listed(3)); put(listed(g)); put(behind(1)); put(behind(2));
    switch (many(2)) { case 8: put(1); break; default: put(2); }
    a = loop(5); b = a + many(a); c[0] = loop(a); c[1] = b; put(a); put(b); put(c[0]); put(c[1]);
    s.y = loop(s.x); c[loop(2)] = narrow('q'); put(s.y); put(c[1]);
    if (!loop(1) || many(3)) put(5); r = (g++, loop(g + 4), many(g)); put(r); put(g);
    put(far_pascal(k, g)); put(quick(k, 2, g)); put(*moved((int _far *)results, 2) + 1); put(counts(0));
}
