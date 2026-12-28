/* switches: /AM /G2s /Oxs; /AM /G2s /Ox */
extern long g, h; extern unsigned long u; extern int i; extern int e1(int); extern int el(long);
long _near a1(long a) { return g *= a; }
long _near a2(long a) { return g /= a; }
long _near a3(void) { return h = g %= 10; }
long _near a4(long *p) { return *p *= 5; }
long _near a5(long _far *p, long a) { return *p /= a; }
int _near a6(long a) { if ((g *= a) != 0) return 1; return 0; }
int _near a7(long a) { return el(g *= a); }
int _near a8(long a) { return (int)(g /= a); }
unsigned long _near a9(unsigned long a) { return u /= a; }
long _near b1(long a) { long v = a; v *= g; e1(1); return v; }
long _near b2(int n) { return g <<= n; }
long _near b3(long a) { return g = g * a; }
void _near b4(long a) { h = g *= a; }
long _near b5(long a) { return (a *= g) + 1; }
