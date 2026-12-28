/* switches: /AM /G2s /Oxs */
extern int e0(void); extern int e1(int); extern int e2(int,int); extern int g, h, k; extern char *gp; extern int gi[]; extern unsigned char gb[]; struct s { int a, b; char *p; int *q; }; 
int a1(int i) { g = gi[i]; h = gi[i + 1]; return 0; }
int a2(int i) { gi[i] = 5; gi[i + 1] = 6; return 0; }
int a3(int i) { gi[i]++; return gi[i]; }
int a4(int i, int j) { gi[i] = gi[j]; return gi[i]; }
int a5(int i, int *p) { g = p[i]; h = p[i + 1]; return 0; }
int a6(struct s *p) { g = p->q[1]; h = p->q[2]; return 0; }
int a7(struct s *p) { g = p->a; h = p->q[2]; return 0; }
int a8(struct s *p) { p->q[1] = 5; p->q[2] = 6; return 0; }
int a9(void) { g = h; k = h; return h; }
int b1(void) { gp[1] = 5; gp[2] = 6; return 0; }
int b2(void) { g = gp[1]; h = gp[2]; return 0; }
int b3(int a) { g = a * 5; h = a * 5; return 0; }
int b4(int a, int b) { g = a + b; h = a + b; return 0; }
int b5(int a, int b) { g = a + b; h = a + b + 1; return 0; }
int b6(int a, int b) { if (a + b) return a + b; return 5; }
int b7(int a) { g = gi[3]; h = gi[3]; return 0; }
int b8(int a) { return gi[a] + gi[a + 1]; }
int b9(int a) { return gi[a] ? gi[a] : 5; }
int c1(int a) { e1(gi[a]); return gi[a]; }
int c2(int a) { return e2(gi[a], gi[a + 1]); }
int c3(int a, int b) { g = gi[a]; gi[b] = 3; h = gi[a]; return 0; }
int c4(int a) { g = a << 3; h = a << 3; return 0; }
int c5(int a) { g = -a; h = -a; return 0; }
int c6(int a) { g = a + 1; h = a + 1; return 0; }
int c7(int a) { g = a & 7; h = a & 7; return 0; }
