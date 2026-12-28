/* switches: /AM /G2w /Oxs /Ge; /AM /G2w /Ox /Ge; /AL /G2 /Oxs /Ge; /AM /G0 /Oxs /Ge; /AM /Ge /G2 /Oxs; /AM /G2w /Os */
extern int h(int); extern int g; extern int hp(int *); extern int hb(char *);
int a1(void) { return g; }
int a2(int x) { return x; }
void a3(int x) { h(x); }
void a4(void) { int i; hp(&i); }
void a5(void) { char b[100]; hb(b); }
void a6(void) { char b[200]; hb(b); hb(b + 1); }
void a7(int x) { g = h(x); h(x); }
void a8(int x, int y) { int a = h(x), b = h(y); h(a); h(b); h(a); }
void a9(void) { }
int _pascal b1(int x) { return h(x); }
int _near b2(int x) { return h(x); }
int _cdecl b3(int x) { char b[3]; hb(b); return x; }
int _far _pascal _export _loadds b4(int x) { return h(x); }
int _far _loadds b5(int x) { return h(x); }
