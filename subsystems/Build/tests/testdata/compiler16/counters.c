/* switches: /AM /G2s /Ox; /AM /G2s /Oxs */
extern int h(int); extern int g, *q; extern unsigned u;
void d1(int n) { while (n > 0) { h(1); n--; } }
void d2(int n) { while (n > 0) { h(n); n--; } }
void d3(int n) { while (n > 0) { h(1); n -= 2; } }
void d4(int n) { while (n > 1) { h(1); n--; } }
void d5(int n) { while (n > 0) { n--; h(1); } }
void d6(int n) { do { h(1); n--; } while (n > 0); }
void d7(int n) { for (; n > 0; n--) { if (h(1)) n = g; } }
void d8(int n) { for (; n > 0; n--) if (h(1)) n--; }
void d9(int n) { for (; n > 0; --n) if (h(1)) continue; }
void d10(int n) { int i; for (i = n; i > 0; i--) h(1); }
void d11(int n) { int i; for (i = 0; i < n; i++) h(1); }
void d12(int n) { int i; for (i = 0; i < 10; i++) h(1); }
void d13(int n) { int i; for (i = 3; i < 10; i++) h(1); }
void d14(int n) { int i; for (i = 0; i < n; i++) g += n; }
void d15(int n) { int i; for (i = n; i >= 0; i--) h(1); }
void d16(int n) { int i; for (i = 9; i > 0; i--) h(i); }
int d17(int n) { int i; for (i = 0; i < n; i++) h(1); return i; }
void d18(int n) { int i; for (i = 0; i < 10; i += 3) h(1); }
void d19(int n) { int i; for (i = 0; i <= n; i++) h(1); }
void d20(void) { unsigned i; for (i = 0; i < u; i++) h(1); }
int s1(int *p, int n) { int s = 0; while (n--) s += *p++; return s; }
void s2(int *p, int n) { while (n--) *p++ = 3; }
int s3(int *p) { int s = 0; while (*p++) s++; return s; }
int s4(int *p) { h(*p++); return *p; }
int s5(int *p) { int s = *p++; s += *p++; return s * *p; }
void s6(void) { q++; }
void s7(int *p) { while (*p) { h(*p); p++; } }
void s8(int i) { while (h(i)) i += 2; }
