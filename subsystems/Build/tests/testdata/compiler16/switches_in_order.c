/* switches: /AM /G2s /Oxs; /AM /G2s /Ox */
extern int a,b,c,d,e; extern int h(int);
void f1(int x) { switch (x) { case 1: a=1; case 2: b=2; break; case 3: c=3; } }
void f2(int x) { switch (x) { case 1: a=1; break; case 2: b=2; case 3: c=3; break; case 4: d=4; } }
void f3(int x) { switch (x) { case 1: a=1; case 2: b=2; case 3: c=3; break; case 4: d=4; } }
void f4(int x) { switch (x) { case 1: a=1; break; case 2: b=2; case 3: c=3; } }
void f5(int x) { switch (x) { case 1: a=1; case 2: b=2; break; default: c=3; } e=1; }
void f6(int x) { switch (x) { case 1: a=1; default: b=2; break; case 2: c=3; } e=1; }
void f7(int x) { switch (x) { case 1: a=1; break; case 2: c=3; default: b=2; } e=1; }
void f8(int x) { switch (x) { case 3: a=1; case 2: b=2; break; case 1: c=3; break; case 4: d=4; } e=1; }
void f9(int x) { switch (x) { case 1: h(1); case 2: h(2); break; case 3: h(3); break; case 4: h(4); break; case 5: h(5); } e=1; }
int g1(int x) { switch (x) { case 1: a=1; case 2: return 5; case 3: c=3; } return 2; }
int g2(int x, int y) { switch (x) { case 1: if (y) { a=1; break; } b=1; break; case 2: if (y) c=3; else d=4; break; case 3: e=3; } return 2; }
int g3(int x, int y) { switch (x) { case 1: if (y) goto bad; b=1; break; case 2: if (y) goto bad; c=1; break; case 3: e=3; } return 2; bad: a=1; return 0; }
int g4(int x, int y) { if (y) { switch (x) { case 1: a=1; break; case 2: b=1; break; } c=1; } else d=1; return y; }
int g5(int x, int y) { switch (x) { case 1: return y; case 2: return y+1; default: return y+2; } }
int g6(int x, int y) { switch (x) { case 1: y=2; break; case 2: y=3; break; default: return y+2; } return y; }
int g7(int x, int y) { switch (x) { case 1: y=2; break; case 2: y=3; break; default: a=1; return 0; } h(y); return 1; }
int g8(int x, int y) { switch (x) { case 1: if (!h(y)) return 0; break; case 2: h(2); return 1; case 3: break; default: return 0; } h(y); return 1; }
int g9(int x, int y) { int i; for (i = 0; i < 9; i++) { switch (x) { case 1: h(i); break; case 2: return 1; case 3: h(3); continue; default: h(7); } h(8); } return y; }
int k1(int x, int y) { while (h(x)) switch (x) { case 1: h(1); break; case 2: h(2); break; case 7: h(7); break; } return y; }
int k2(int x) { switch (x) { case 1: case 5: a=1; break; case 2: case 4: b=1; break; case 3: c=1; } return 1; }
int k3(int x, int y) { switch (x) { case 1: switch (y) { case 5: a=1; break; case 6: a=2; break; } b=1; break; case 2: c=1; break; } return 1; }
long k4(unsigned m, long l) { switch (m) { case 1: h(1); break; case 2: h(2); break; case 0x10: h(3); return 1L; case 0x111: h(4); break; default: return l; } return 0L; }
