/* switches: /AM /G2s /Oxs */
struct s { int i; char c; char d; long l; };  extern int g, h; extern char gc;
void a1(struct s *p) { p->c = 1; p->i = 2; }
void a2(struct s *p) { p->c = 1; p->d = 2; }
void a3(char *p) { p[1] = 1; p[2] = 2; }
void a4(char *p) { p[0] = 1; p[1] = 2; }
void a5(char *p) { *p = 1; *(int *)(p + 2) = 2; }
void a6(char *p) { p[1] = 1; *(int *)(p + 2) = 2; }
void a7(int *p) { p[1] = 1; *(char *)(p + 2) = 2; }
void a8(int *p) { p[1] = 1; *(char *)p = 2; }
void a9(char *p) { *(int *)p = 1; *(int *)(p + 2) = 2; }
void b1(char *p) { *(int *)p = 1; g = (int)p; }
void b2(char *p) { h = (int)p; g = (int)p; }
int b3(char *p) { h = (int)p; g = *(int *)p; }
int b4(char *p) { h = ((int *)p)[1]; g = *(int *)p; }
int b5(int *p) { h = p[1]; g = p[2]; gc = 1; }
int b6(int *p) { h = p[1]; g = p[2]; gc++; }
int b7(int *p, char c) { h = p[1]; g = p[2]; gc = c; }
int b8(int *p) { char c = gc; h = p[1]; g = p[2]; return c; }
int b9(int *p) { h = p[1]; g = p[2]; return gc == 5; }
int c1(int *p) { h = p[1]; g = p[2]; return 5; }
int c2(struct s *p) { p->c++; p->i = 1; }
int c3(struct s *p) { p->c |= 5; p->i = 1; }
int c4(struct s *p) { p->i |= 5; p->i = 1; }
int c5(struct s *p) { p->c = 0; p->i |= 5; }
int c6(struct s *p) { p->c = 0; p->i = 5; gc = 3; }
int c7(struct s *p) { p->c = (char)g; p->i = 5; }
int c8(struct s *p) { p->c = gc; p->i = 5; }
int c9(struct s *p) { p->c = p->d; }
int d1(struct s *p, struct s *q) { p->c = q->d; p->i = q->i; }
int d2(struct s *p, struct s *q) { p->c = 1; p->i = q->i; }
int d3(struct s *p, unsigned char *q) { p->i = 1; p->l = 2; *q = 3; }
int d4(struct s *p) { p->i = 1; p->l = 2; return gc; }
int d5(char *p) { g = p[1] == 3 ? 5 : 6; h = (int)p; }
