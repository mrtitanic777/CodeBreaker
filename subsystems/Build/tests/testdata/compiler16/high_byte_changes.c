/* switches: /AM /G2s /Oxs; /AM /G2s /Ox */
extern int g; extern int e1(int); extern int e2(int, int); extern long gl; extern int _far *fp;
int a1(int a) { return a + 0x100; }
int a2(int a) { return a + 0x5900; }
int a3(int a) { return a - 0x100; }
int a4(int a) { return a - 0x5900; }
int a5(int a) { return g + 0x200; }
int a6(int a) { g += 0x200; return 0; }
int a7(int a) { return e1(a) + 0x300; }
int a8(int a, int b) { return a + b + 0x1000; }
int a9(int a) { return e1(a + 0x100) + a; }
int b1(int a) { int v = e1(a); e1(v); return e1(v + 0x100); }
int b2(int a) { return e2(a + 0x100, a + 0x200); }
int b3(int a) { return e1((int)&g + 0x100); }
long b4(int a) { return gl + 0x100; }
int b5(int a) { return *(int *)(a + 0x100); }
int b6(int *p) { return e1((int)(p + 0x100)); }
int b7(int a) { return a + 0x8000; }
int b8(int a) { return a + 0xFF; }
int b9(int a) { return (a ^ 0x5500); }
int c1(int a) { return (a & 0x55FF); }
int c2(int a) { return (a | 0x5500); }
int c3(int a) { a += 0x100; e1(a); return a; }
int c4(int a) { return fp[a + 0x100]; }
