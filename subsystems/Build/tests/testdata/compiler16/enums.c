/* switches: /AM /G2s /Oxs */
enum e { A, B }; extern enum e x; extern int h(int); struct s { enum e a; int b; }; extern struct s v; enum big { P = 1, Q = 300 }; extern enum big y;
int e1(void) { return sizeof(enum e); }
int e2(void) { return sizeof(struct s); }
int e3(void) { return x; }
void e4(enum e k) { x = k; }
int e5(void) { return v.b; }
int e6(void) { return sizeof(enum big); }
int e7(enum e k) { return h(k); }
