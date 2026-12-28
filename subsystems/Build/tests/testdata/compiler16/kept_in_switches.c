/* switches: /AM /G2s /Oxs */
extern int e0(void); extern int e1(int); extern int e2(int, int); extern int e3(int); extern int e4(int); extern int e5(int); extern int g, h;
void s2(int p) { switch (g) { case 1: e1(p); break; case 2: e3(p); break; } }
void s3(int p) { switch (g) { case 1: e1(p); break; case 2: e3(p); break; case 3: e4(p); break; } }
void s4(int p) { switch (g) { case 1: e1(p); break; case 2: e3(p); break; case 3: e4(p); break; case 4: e5(p); break; } }
void s5(int p) { switch (g) { case 1: e1(p); break; case 2: e3(p); break; case 3: e4(p); break; case 4: e5(p); break; case 5: e1(p); e0(); break; } }
void t2(int p) { switch (g) { case 1: e1(p); e1(p); break; case 2: e3(p); break; } }
void t3(int p) { switch (g) { case 1: e1(p); e1(p); break; case 2: e3(p); e3(p); break; } }
void c3(int p) { if (g == 1) e1(p); else if (g == 2) e3(p); else e4(p); }
void c4(int p) { if (g == 1) e1(p); else if (g == 2) e3(p); else if (g == 3) e4(p); else e5(p); }
void c5(int p) { if (g == 1) e1(p); else if (g == 2) e3(p); else if (h == 3) e4(p); }
void d3(int p) { if (g == 1) e1(p); else if (g == 2) e1(p); else if (h == 3) e1(p); }
void r3(int p) { if (g == 1) { e1(p); return; } if (g == 2) { e3(p); return; } if (h == 3) { e4(p); return; } }
void r4(int p) { if (g == 1) { e1(p); return; } if (g == 2) { e3(p); return; } if (h == 3) { e4(p); return; } e5(p); }
void i3(int p) { if (g == 1) e1(p); if (g == 2) e3(p); if (h == 3) e4(p); }
void u3(int p) { if (g == 1) { e1(p); e0(); } else if (g == 2) { e3(p); e0(); } else if (h == 3) { e4(p); e0(); } }
void v3(int p) { if (g == 1) { h = p; e0(); } else if (g == 2) { h = p + 1; e0(); } else if (h == 3) { h = p + 2; e0(); } }
void w3(int p) { if (g == 1) h = p; if (g == 2) h = p + 1; if (g == 3) h = p + 2; }
void x3(int p) { if (g == 1) h = p; if (g == 2) h = p + 1; if (g == 3) h = p + 2; e0(); }
void y3(int p) { if (g == 1) h = p; if (g == 2) h = p + 1; if (g == 3) h = p + 2; if (g == 4) e0(); }
void z3(int *q) { if (g == 1) *q = 1; if (g == 2) *q = 2; if (g == 3) *q = 3; e0(); }
void z2(int *q) { if (g == 1) *q = 1; if (g == 2) { *q = 2; q[1] = 1; } e0(); }
void z1(int *q) { if (g == 1) { *q = 2; q[1] = 1; } e0(); }
int n3(int p) { if (g == 1) return e1(p); if (g == 2) return e3(p); if (h == 3) return e4(p); return 0; }
void m3(int p, int q) { if (g == 1) e1(p); if (g == 2) e1(q); if (g == 3) { e1(p); e1(q); } }
void m4(int p, int q) { if (g == 1) e1(p); if (g == 2) e1(q); if (g == 3) e2(p, q); if (g == 4) e2(q, p); }
