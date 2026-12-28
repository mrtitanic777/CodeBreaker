/* switches: /AM /G2s /Oxs */
extern int e0(void); extern int e1(int); extern int ep(int *); extern int g, h; extern unsigned char *gp; extern unsigned char gb[];
int a1(int a) { e0(); g = a & 0xff; return 0; }
int a2(int a, int b) { h = b; g = a & 0xff; return 0; }
int a3(int a) { h = 5; g = a & 0xff; return 0; }
int a4(int a, int b) { g = a & 0xff; e1(b); return e1(b); }
int a5(int a) { int v; ep(&v); g = a & 0xff; return v; }
int a6(int a) { int v; g = a & 0xff; ep(&v); return v; }
int a7(int a, int b) { int v; g = a & 0xff; ep(&v); e1(b); e1(b); return v; }
int a8(int *p) { h = 5; g = *p & 0xff; return 0; }
int a9(unsigned char *p) { h = p[1]; g = p[2]; return 0; }
int b1(unsigned char *p) { e0(); g = *p; return 0; }
int b2(unsigned char *p) { e0(); g = *p; e0(); return *p; }
int b3(int i) { g = gb[i]; return 0; }
int b4(int i) { g = gb[i]; h = gb[i + 1]; return 0; }
int b5(void) { int v; ep(&v); g = v & 0xff; return 0; }
int b6(unsigned char far *p) { g = *p; return 0; }
int b7(unsigned char far *p) { g = p[1]; h = p[2]; return 0; }
int b8(int a, unsigned char *p) { return e1(a) + *p; }
int b9(unsigned char a, unsigned char b) { return a + b; }
int c1(unsigned char a, unsigned char b) { g = a; h = b; return 0; }
int c2(unsigned char *p) { p++; e0(); g = *p; p++; g = *p; return 0; }
unsigned long c3(unsigned char a) { return a; }
int c4(unsigned char **p) { g = **p; return 0; }
