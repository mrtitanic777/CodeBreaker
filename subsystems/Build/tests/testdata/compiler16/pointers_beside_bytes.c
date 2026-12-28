/* switches: /AM /G2s /Oxs */
extern int e0(void); extern int g, h, k; extern unsigned char gb[]; extern char *gp; extern int e1(int); struct s { int a, b, c; char d; }; extern struct s gs[]; struct t { int a; char *b; };
int a1(int a, char *p) { h = p[1]; g = p[2]; return a; }
int a2(char *p) { char *q = gp; h = q[1]; g = q[2]; return 0; }
int a3(char *p) { if (h) { h = p[1]; g = p[2]; } return 0; }
int a4(char *p) { if (p[1] == 3) { h = p[1]; g = p[2]; } return 0; }
int a5(char *p) { h = p[1]; e0(); g = p[2]; return 0; }
int a6(int i) { h = gb[i]; g = gb[i + 1]; return i; }
int a7(int i, int j) { h = gb[i]; g = gb[j]; return 0; }
int a8(int i, int j) { h = gb[i]; g = gb[j]; k = gb[i] + gb[j]; return 0; }
int a9(int i) { h = gs[i].d; g = gs[i].a; return 0; }
int b1(struct t *p) { h = p->a; g = *p->b; return 0; }
int b2(struct t *p) { h = p->a; g = *p->b; k = p->b[1]; return 0; }
int b3(char *p) { return p[0] == 'a' && p[1] == 'b'; }
int b4(char *p) { *p++ = 5; *p++ = 6; return (int)p; }
int b5(char *p) { h = p[1]; return (int)p; }
int b6(char *p) { h = (int)p; return p[1]; }
int b7(char *p) { return e1(p[1]) + e1(p[2]); }
int b8(char *p, int a) { p[1] = (char)a; p[2] = (char)a; return 0; }
int b9(char *p) { return p[1] | (p[2] << 8); }
int c1(int *p) { p[1]++; p[2] = *(char *)p; return 0; }
int c2(int *p) { *(long *)p = 5; p[2] = 3; return 0; }
long c3(int *p) { return (long)p[1] * g; }
long c4(int *p, int *q) { return (long)p[1] * q[2]; }
int c5(char *p) { p[1]++; p[2]--; return 0; }
int c6(char *p) { p[1] &= 5; p[2] |= 3; return 0; }
int c7(char *p) { while (p[1]) { h = p[1]; g = p[2]; p++; } return 0; }
int c8(char *p) { switch (p[1]) { case 1: return p[2]; case 2: return p[3]; } return 0; }
int c9(char *p, char *q) { h = p[1]; g = q[2]; return 0; }
int d1(char *p, char *q) { h = p[1]; g = q[2]; k = p[3]; return 0; }
int d2(char *p, int *q) { h = p[1]; g = p[2]; k = q[3]; return 0; }
int d3(char *p, int *q) { h = q[1]; g = p[2]; k = q[3]; return 0; }
