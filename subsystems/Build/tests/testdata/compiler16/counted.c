/* switches: /AM /G2s /Ox; /AM /G2s /Oxs; /AM /G2sw /Ox */
extern int h(int); extern int g; extern unsigned u;
void c1(int n) { int i; for (i = 1; i < n; i++) h(1); }
void c2(int n) { int i; for (i = 0; i < n; i += 2) h(1); }
void c3(unsigned n) { unsigned i; for (i = 0; i < n; i++) h(1); }
void c4(int n, int m) { int i, j; for (i = 0; i < n; i++) for (j = 0; j < m; j++) h(1); }
void c5(int n) { int i; for (i = 0; i < n; i++) { if (h(1)) break; } h(2); }
void c6(int n) { int i; for (i = 0; i < n; i++) { if (h(1)) continue; h(2); } }
void c7(int n) { int i; n = h(3); for (i = 0; i < n; i++) h(1); }
void c8(void) { int i; for (i = 0; i < g; i++) h(1); }
void c9(int n) { int i; for (i = 0; i < n; i++) h(n); }
void c10(int n) { int i; for (i = 0; i < n; i++) { h(1); n--; } }
void c11(void) { int i; for (i = 0; i <= 10; i++) h(1); }
void c12(void) { char i; for (i = 0; i < 10; i++) h(1); }
void c13(void) { long i; for (i = 0; i < 10; i++) h(1); }
void c14(void) { int i; for (i = 0; i != 10; i++) h(1); }
void c15(int n) { int i; for (i = 0; i != n; i++) h(1); }
void c16(int n) { int i = 0; while (i < n) { i++; h(1); } }
void c17(int n) { int i; for (i = 0; i < 2 * n; i++) h(1); }
void c18(int n) { int i; for (i = 0; i < n; i++) h(1); for (i = 0; i < 5; i++) h(2); }
void c19(void) { int i; for (i = 0; i < 1; i++) h(1); }
void c20(int n, int x) { int i, s = x; for (i = 0; i < n; i++) s = h(s); h(s); }
void c21(void) { int i = 0; do { h(1); i++; } while (i < 10); }
void c22(int n) { int i = 0; do { h(1); i++; } while (i < n); }
