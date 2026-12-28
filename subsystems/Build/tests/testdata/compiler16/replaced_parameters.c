/* switches: /AM /G2s /Oxs */
extern int g, h, k; extern int e0(void); extern int e1(int); extern int e2(int,int);
void a1(int p) { p = e0(); h = p; if (g) e1(p); }
void a2(void) { int p; p = e0(); h = p; if (g) e1(p); }
void a3(int p) { p = e0(); h = p; if (p) e1(p); }
void a4(void) { int p; p = e0(); h = p; if (p) e1(p); }
void a5(int p) { p = e0(); if (g) e1(p); }
void a6(void) { int p; p = e0(); if (g) e1(p); }
void a7(int p) { p = e0(); if (p) e1(p); }
void a8(void) { int p; p = e0(); if (p) e1(p); }
void a9(int p) { p = e0(); h = p; k = p; if (g) e1(p); }
void b1(void) { int p; p = e0(); h = p; k = p; if (g) e1(p); }
void b2(int p) { p = g; if (p < 5) e1(p); }
void b3(void) { int p; p = g; if (p < 5) e1(p); }
void b4(int p) { p = g; if (h < 5) e1(p); }
void b5(void) { int p; p = g; if (h < 5) e1(p); }
void b6(int p) { p = e0(); h = p; if (g) e1(p); k = p; }
void b7(int p) { p = e0(); h = p; if (g) e1(p); else e2(p, 5); }
