/* switches: /AM /G2sw /Ox; /AM /G2s /Oxs */
extern int _based(_segname("_CODE")) c;
extern long _based(_segname("_CODE")) cl;
extern char _based(_segname("_CODE")) ca[10];
struct s { int a; int b[4]; };
extern struct s _based(_segname("_CODE")) cs;
extern void f(void _far *), g(void _near *);
int r1(void) { return c; }
void w1(int x) { c = x; }
void w2(void) { c = 5; }
long r2(void) { return cl; }
char r3(int i) { return ca[i]; }
int r4(int i) { return cs.b[i] + cs.a; }
void a1(void) { f(&c); }
void a2(void) { f(ca + 3); }
int a3(void) { return (int)ca; }
int a4(void) { return (unsigned)&cs.b[2]; }
void up(int i) { c += i; c++; }
int lp(int n) { int i, s = 0; for (i = 0; i < n; i++) s += ca[i]; return s; }
