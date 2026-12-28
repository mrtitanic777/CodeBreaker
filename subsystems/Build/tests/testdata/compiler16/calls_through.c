/* switches: /AM /G2sw /Ox; /AM /G2s /Oxs */
typedef int __cdecl code();
extern unsigned g, gs, go;
extern unsigned long gl;
extern code _far *fp;
extern code _near *np;
struct s { int k; code _far *f; };
int a1(void) { return (*(code __near *)(code *)g)(); }
int a2(void) { return (*(code __near *)g)(); }
int a3(void) { return (*(code *)g)(); }
int a4(void) { return (*(code *)gl)(); }
int a5(void) { return (*(code _far *)(((unsigned long)gs << 16) | go))(); }
int a6(int x) { return (*(code _far *)gl)(x); }
int a7(code _far **p) { return (**p)(); }
int a8(struct s *p) { return p->f(); }
int a9(int x) { return x ? fp(1) : 0; }
int b1(unsigned s, unsigned o) { return (*(code _far *)(((unsigned long)s << 16) | o))(3); }
int b2(int i) { return (*(code _near *)(g + i))(); }
extern code _far *get(void);
int b3(void) { return get()(); }
int b4(void) { return (*get())(1, 2); }
