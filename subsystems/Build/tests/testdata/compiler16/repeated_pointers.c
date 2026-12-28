/* switches: /AM /G2s /Oxs */
extern int e0(void); extern int e1(int); extern int e2(int,int); extern int g, h, k; extern char *gp; extern int *gq; extern int gi[]; struct s { int a, b; char *p; int *q; struct s *n; }; 
int a1(void) { gq[1] = 5; gq[2] = 6; return 0; }
int a2(struct s *p) { p->a = 5; g = p->b; p->a = 6; h = p->b; return 0; }
int a3(struct s *p) { p->p[1] = 5; p->p[2] = 6; return 0; }
int a4(struct s *p) { p->n->a = 5; p->n->b = 6; return 0; }
int a5(struct s *p, int *q) { p->q[1] = 5; q[1] = 3; p->q[2] = 6; return 0; }
int a6(struct s *p) { g = p->b; h = p->b; return 0; }
int a7(struct s *p) { p->q[1] = 5; e0(); p->q[2] = 6; return 0; }
int a8(struct s *p) { p->q[1] = 5; p->q = 0; p->q[2] = 6; return 0; }
int a9(struct s *p) { p->q[1] = 5; p->a = 4; p->q[2] = 6; return 0; }
int b1(struct s *p, struct s *q) { p->q[1] = 5; q->q = 0; p->q[2] = 6; return 0; }
int b2(struct s *p, struct s *q) { g = p->a; q->b = 5; h = p->a; return 0; }
int b3(struct s *p, struct s *q) { g = p->a; q->a = 5; h = p->a; return 0; }
int b4(struct s *p) { g = gi[p->a]; h = gi[p->a]; return 0; }
int b5(struct s *p) { g = gi[p->a]; k = gi[p->a + 1]; h = p->a; return 0; }
int b6(int **p) { g = (*p)[1]; h = (*p)[2]; return 0; }
int b7(int **p) { (*p)[1] = 1; (*p)[2] = 2; return 0; }
int b8(int **p) { **p = 1; **p = 2; (*p)++; return **p; }
int b9(int i) { gi[i] = 3; g = gi[2]; gi[i + 1] = 4; h = gi[2]; return 0; }
int c1(int **p) { g = **p; e0(); h = **p; return 0; }
int c2(struct s *p) { g = p->n->a; h = p->n->n->a; k = p->n->n->b; return 0; }
int c3(void) { g = *gq; h = gq[1]; k = gq[2]; return 0; }
int c4(int a) { e1(a + 1); return e1(a + 1); }
int c5(int a) { e1(a * 5); return e1(a * 5); }
int c6(int a, int b) { e1(a + b); return e1(a + b); }
int c7(int a) { e1(a << 1); return e1(a << 1); }
int c8(int a) { return e2(a + 1, a + 1); }
int c9(int a) { return e2(a * 5, a * 5); }
int d1(int a) { return (a + 1) * (a + 1); }
int d2(int a, int b) { return (a - b) * (a - b); }
int d3(int a) { g = a / 7; h = a / 7; k = a % 7; return 0; }
int d4(char *p) { g = *p; h = *p; return 0; }
int d5(int a, int b) { gi[a + b] = 3; gi[a + b + 1] = 4; return 0; }
int d6(int a) { int v = gi[a]; gi[a] = gi[a + 1]; gi[a + 1] = v; return 0; }
long d7(int a) { return (long)gi[a] + gi[a + 1]; }
