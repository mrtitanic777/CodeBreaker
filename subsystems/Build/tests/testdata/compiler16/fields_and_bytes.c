/* switches: /AM /G2s /Oxs */
struct s { char c; int i; long l; char *p; };  extern int g, h; extern char gc;
void a1(struct s *p) { p->c = 1; p->i = 2; }
void a2(struct s *p) { p->i = 2; p->c = 1; }
void a3(struct s *p) { p->c = 1; p->l = 2; }
void a4(struct s *p) { p->c = 1; p->c = 2; }
void a5(struct s *p) { p->c = 1; p->i = 2; p->l = 3; }
void a6(struct s *p, int i) { p->c = 1; p->i = i; }
void a7(struct s *p, char c) { p->c = c; p->i = 1; }
void a8(struct s *p) { p->i = 2; g = p->c; }
void a9(struct s *p) { p->i = p->c; }
void b1(struct s *p) { p->c = (char)p->i; }
void b2(struct s *p) { p->i = 2; p->l = 1; gc = 5; }
void b3(struct s *p) { p->i = 2; p->l = g; gc = (char)h; }
void b4(struct s *p) { p->c = 1; p->i = 2; p->c = 3; }
void b5(struct s *p) { p->c = 1; p->p = 0; }
void b6(struct s *p) { p->i++; p->c = 1; }
void b7(struct s *p) { p->c = 1; g = p->i; }
void b8(struct s *p, char c, int i, long l) { p->c = c; p->i = i; p->l = l; }
void b9(struct s *p, int i, long l) { p->i = i; p->l = l; }
void c1(struct s *p, char c, long l) { p->c = c; p->l = l; }
void c2(struct s *p, char c, long l) { p->l = l; p->c = c; }
