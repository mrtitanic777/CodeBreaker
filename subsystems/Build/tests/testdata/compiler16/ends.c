/* switches: /AM /G2s /Ox; /AM /G2s /Oxs */
/* The ways out of a function, code that is there twice, and the order of the variables in the frame. */
int f(int); int k(void); extern int a, b; void h(int, int); void z1(char *); void z2(int *); void z3(long *);
int d1(int m) { if (m == 1) { a = 5; b = 6; k(); } else { a = 9; b = 6; k(); } a = 0; return 0; }
int d2(int m) { if (m == 1) { f(1); return 1; } if (m == 2) { f(2); return 1; } if (m == 3) { f(3); return 1; } return 0; }
int d3(int m) { if (m == 1) { f(1); k(); a = 4; return 1; } if (m == 2) { h(2, 1); k(); a = 4; return 1; } return 0; }
void d4(int m) { if (m == 1) { f(1); return; } if (m == 2) { f(2); return; } f(3); }
void d5(int m) { switch (m) { case 1: f(3); break; case 2: f(4); break; case 7: f(5); break; default: k(); } }
int d6(int m) { if (m == 0) return 0; if (m == 1) return 0; k(); return 0; }
int d7(int m) { if (m == 0) { k(); return 0; } if (m == 1) { f(2); return 0; } a = 1; return 0; }
int d8(int m) { if (m == 0) { a = 0; f(0); } return m; }
int d9(int m) { if (a == 3) { b = 3; f(3); } return m; }
int o1(void) { int x; char buf[20]; int y; z2(&y); z1(buf); z2(&x); return x + y; }
int o2(void) { char buf[20]; int x; int y; z2(&x); z2(&y); z1(buf); return x + y; }
int o3(void) { int x; long l; char c; int y; z1(&c); z3(&l); z2(&y); z2(&x); return x; }
int o4(void) { char b1[7]; char b2[8]; struct { int a, b; } s; int x; z2(&x); z2(&s.a); z1(b2); z1(b1); return x; }
int o5(void) { int x = 0; int y; z2(&y); return f(x) + y; }
int r1(int m, int w) { if (m == 5) { f(w); return 1; } if (m == 6) { f(m); return 1; } return 0; }
int c1(int m) { switch (m) { case 1: f(3); return 0; case 2: f(4); return 0; case 3: f(5); return 0; } return 1; }
int c2(int m) { if (m == 1) { a = 1; b = 2; } else if (m == 2) { a = 2; b = 2; } return m; }
int c3(int m) { if (m == 1) { a = 1; b = 2; return 7; } if (m == 2) { a = 2; b = 2; return 7; } k(); return m; }
