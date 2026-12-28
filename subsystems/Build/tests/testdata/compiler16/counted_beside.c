/* switches: /AM /G2s /Ox */
extern int h(int); extern int g; extern unsigned u;
void c1(int n, int x) { int i; for (i = 0; i < n; i++) h(x); }
void c2(int n) { int i, s = 0; for (i = 0; i < n; i++) s = h(s); }
int c3(int n) { int i, s = 5; for (i = 0; i < n; i++) s = h(s); return s; }
int c4(int n, int s) { int i; for (i = 0; i < n; i++) s = s * 3; return s; }
int c5(int n, int s) { int i; for (i = 0; i < n; i++) s += g; return s; }
void c6(int n, int *p) { int i; for (i = 0; i < n; i++) *p++ = 0; }
void c7(int n, int *p, int *q) { int i; for (i = 0; i < n; i++) *p++ = *q++; }
void c8(int n, char *p) { int i; for (i = 0; i < n; i++) h(*p++); }
void c9(int n, int x, int y) { int i; for (i = 0; i < n; i++) h(x + y); }
void c10(int n, char far *p) { int i; for (i = 0; i < n; i++) *p++ = 1; }
void c11(int n, int m) { int i; for (i = 0; i < n; i++) h(1); for (i = 0; i < m; i++) h(2); }
void c12(int x, int n) { int i; h(x); for (i = 0; i < n; i++) h(1); }
