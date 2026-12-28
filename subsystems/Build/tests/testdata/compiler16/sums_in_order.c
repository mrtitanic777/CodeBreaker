/* switches: /AM /G2s /Oxs */
struct S { int a, b, c; }; extern int g; int near q1; static int s1; extern int h; int near q2; static int s2; extern struct S es; extern int _far _pascal P0(void);
int _near a1(void) { if (g > h) return 1; return 0; }
int _near a2(void) { if (h > g) return 1; return 0; }
int _near a3(void) { if (q1 > q2) return 1; return 0; }
int _near a4(void) { if (q2 > q1) return 1; return 0; }
int _near a5(void) { if (s1 > s2) return 1; return 0; }
int _near a6(void) { if (s2 > s1) return 1; return 0; }
int _near a7(void) { if (g > q1) return 1; return 0; }
int _near a8(void) { if (q1 > g) return 1; return 0; }
int _near a9(void) { if (s1 > h) return 1; return 0; }
int _near b1(void) { if (h > s1) return 1; return 0; }
int _near b2(void) { if (s2 > g) return 1; return 0; }
int _near b3(void) { if (g > s2) return 1; return 0; }
int _near b4(void) { if (es.a > es.b) return 1; return 0; }
int _near b5(void) { if (es.b > es.a) return 1; return 0; }
int _near b6(struct S *p) { if (p->a > p->b) return 1; return 0; }
int _near b7(struct S *p) { if (p->b > p->a) return 1; return 0; }
int _near b8(struct S *p) { return p->a + p->b; }
int _near b9(struct S *p) { return p->b + p->a; }
int _near c1(struct S *p, struct S *q) { return p->b + q->a; }
int _near c2(struct S *p, struct S *q) { return q->a + p->b; }
int _near c3(struct S *p, struct S *q) { return q->a + p->b + p->a; }
int _near c4(struct S *p, int a) { return a + p->b + a; }
int _near c5(struct S *p, int a, int b) { return a + p->b + b; }
int _near c6(struct S *p, int a, int b) { return (b & a) + p->b; }
int _near c7(int a, int b, int c) { return (c & b) + a; }
int _near c8(int a, int b, int c) { return a + (c & b); }
int _near c9(int a, int b, int c) { return (c & a) + (b & a); }
int _near d1(int a, int b, int c) { return (b & a) + (c & a); }
int _near d2(int a, int b, int c) { return c & a & b; }
int _near d3(int a, int b, int c) { return c * a * b; }
int _near d4(int a, int b, int c) { return c - a - b; }
int _near d5(int a, int b, int c) { return a - c + b; }
int _near d6(int a, int b, int c) { return c + b - a; }
int _near d7(int a, int b, int c) { return b + c - a; }
int _near d8(int a, int b) { return b + 5 + a; }
int _near d9(int a, int b) { return (b + 5) + (a + 3); }
int _near e1(int a, int b) { return b + a + 1; }
int _near e2(int a, int b) { return b * 2 + a; }
int _near e3(int a, int b) { return a * 2 + b; }
int _near e4(int a, int b) { return a * 2 + b * 2; }
int _near e5(int a, int b) { return b * 2 + a * 2; }
int _near e6(int a, int b) { return a * 3 + b * 5; }
int _near e7(int a, int b) { return b * 5 + a * 3; }
int _near e8(int a, int b) { return P0() + b + a; }
int _near e9(int a, int b) { return b + a + P0(); }
int _near f1(int a, int b) { if (b + a > P0()) return 3; return 4; }
int _near f2(int a, int b, int c, int d) { return d + b + a + c; }
int _near f3(int a, int b, int c, int d) { return (d + b) - (a + c); }
int _near f4(int a, int b, int c, int d) { return (d + b) * (a + c); }
int _near f5(int a, int b, int c, int d) { return (a + b) * (d + c); }
int _near f6(int a, int b, int c, int d) { if (d + b > a + c) return 3; return 4; }
int _near f7(int a, int b, int c, int d) { if (a + c > d + b) return 3; return 4; }
long _near f8(long a, long b, long c) { return c + a + b; }
long _near f9(long a, long b) { return b & a; }
