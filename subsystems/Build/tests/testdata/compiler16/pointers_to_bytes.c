/* switches: /AM /G2s /Oxs */
extern int e0(void); extern int g, h, k; extern unsigned char gb[]; extern int gi[]; extern char c; struct s { int a, b, c; char d; };
int a1(int *p) { h = p[1]; g = p[2]; return 0; }
int a2(unsigned char *p) { h = p[1]; g = p[2]; return 0; }
int a3(unsigned char *p) { h = p[1]; return p[2]; }
int a4(unsigned char *p) { return p[1] + p[2]; }
int a5(char *p) { h = p[1]; g = p[2]; return 0; }
int a6(char *p) { c = p[1]; g = 5; return 0; }
int a7(char *p) { p[1] = 5; p[2] = 6; return 0; }
int a8(char *p, char *q) { p[1] = q[2]; p[2] = q[1]; return 0; }
int a9(struct s *p) { h = p->a; g = p->d; return 0; }
int b1(struct s *p) { g = p->d; h = p->a; return 0; }
int b2(unsigned char *p) { if (p[1] == 3) return 5; return p[2]; }
int b3(unsigned char *p) { if (p[1] > g) return 5; return p[2]; }
int b4(int i) { g = gi[i]; h = gi[i + 1]; return 0; }
int b5(char far *p) { g = p[1]; h = p[2]; return 0; }
int b6(int far *p) { g = p[1]; h = p[2]; return 0; }
int b7(unsigned char *p) { h = p[1]; g = 5; k = p[2]; return 0; }
int b8(unsigned char *p) { h = p[1]; return 0; }
int b9(unsigned char *p) { h = p[1]; g = p[2]; k = p[3]; return 0; }
int c1(unsigned *p) { g = p[1] >> 8; h = p[2] & 0xff; return 0; }
long c2(int *p) { return (long)p[1] * p[2]; }
int c3(int *p) { g = p[1] * 3; h = p[2]; return 0; }
int c4(int *p) { g = p[1] * 7; h = p[2]; return 0; }
int c5(int *p) { g = p[1] / 7; h = p[2]; return 0; }
