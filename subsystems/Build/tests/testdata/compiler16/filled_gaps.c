/* switches: /AM /G2s /Oxs */
extern int e0(void); extern int g, h, k; extern int *gq; extern char *gp; struct s { int a, b; char *p; int *q; };
int a1(void) { gq[1] = 5; return 0; }
int a2(void) { gq[1] = 5; return 7; }
int a3(void) { gq[1] = 5; return g; }
int a4(int a) { gq[1] = a; return a; }
int a5(int a) { gq[1] = 5; return a; }
int a6(void) { gq[1] = 5; h = 3; return 0; }
int a7(void) { gq[1] = 5; h = g; return 0; }
int a8(struct s *p) { p->a = 1; return 0; }
int a9(struct s *p) { p->a = 1; p->b = 0; return 0; }
int b1(struct s *p) { p->a = 0; p->b = 0; return 0; }
int b2(struct s *p) { p->a = 0; return 0; }
int b3(void) { g = 0; h = 0; return 0; }
int b4(void) { g = 0; return 0; }
int b5(struct s *p) { p->a = 0; g = 0; }
int b6(struct s *p) { p->a = 0; e0(); return 0; }
int b7(struct s *p) { *p->q = 5; return 0; }
int b8(struct s *p) { h = *p->q; return 0; }
int b9(struct s *p) { ++*p->q; return 0; }
int c1(int far *p) { *p = 5; return 0; }
int c2(int far *p) { *p = 5; p[1] = 0; return 0; }
int c3(int far *p) { *p = 0; p[1] = 0; return 0; }
int c4(int far *p) { *p = 0; return 0; }
long c5(int *p) { *p = 5; return 0; }
long c6(int *p) { *p = 5; return 1; }
int c7(int *p, int a) { *p = a; return 0; }
void c8(int *p, int *q) { *p = 5; *q = 3; }
int c9(int *p) { p[1] = 5; g = 7; return 2; }
int d1(char *p) { *p = 5; return 0; }
int d2(char *p) { *p = 0; return 0; }
int d3(struct s *p) { p->q = 0; p->q[2] = 6; return 0; }
