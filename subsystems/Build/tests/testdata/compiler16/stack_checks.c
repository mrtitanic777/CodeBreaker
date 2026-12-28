/* switches: /AM /G2 /Oxs /Ge; /AS /G3 /Oxs /Ge; /AM /G2 /Ox /Ge */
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
int _fastcall b6(int x) { return h(x + g); }
int _fastcall b7(int x, int y) { char b[10]; hb(b); return h(x + y); }
