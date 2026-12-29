/* switches: /AM /G2s /Od /Gw */
/* recorded with the quick generator (Q23.EXE) */
int g; char far *q; long l; extern int _far _pascal other(int, char far *); extern void near helper(int);
int _far a0(int a) { return a + 1; }
int _far _pascal _export a1(int a) { return a + g; }
int _far _pascal _loadds a2(int a) { return a + g; }
int _near a3(int a) { int l; l = a; return l + g; }
int _far _pascal _export a4(int a) { int l; l = a; return l + g; }
void _far _cdecl a5(int a) { int l; l = a; }
void _far _pascal a6(void) { g = 1; }
long _far _pascal a7(int h, unsigned m, unsigned w, long p) { char b[20]; switch (m) { case 1: g = w; break; case 2: other(h, b); break; case 15: helper(w); return 1L; case 273: if (w == 5) return p; break; default: return other(h, q); } return 0L; }
int _far _pascal a8(register int x, register int y) { return x + y; }
