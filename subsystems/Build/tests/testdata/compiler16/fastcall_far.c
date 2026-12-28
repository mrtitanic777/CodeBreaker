/* switches: /AM /G2s /Oxs; /AM /G2sw /Oxs; /AL /G2s /Oxs */
extern int g; extern char c; extern int _far _fastcall x1(int); extern int _far _fastcall x2(int, int); extern int e1(int);
int _far _fastcall a1(int a) { return a + 1; }
int _far _fastcall a2(int a, int b) { return a + b * 2; }
int _far _fastcall a3(int a, int b, int d) { return a + b + d; }
int _far _fastcall a4(char a) { return a; }
int _far _fastcall a5(void) { return g; }
int _far _fastcall a6(int a) { g = a; e1(a); return g; }
int _far _fastcall a7(int a) { return x1(a) + 1; }
int a8(int a) { return x2(a, 5); }
int a9(int a) { return x1(a) + x1(5); }
int _far _fastcall b1(long a) { return (int)(a >> 16); }
int _far _fastcall b2(int *p) { return *p; }
int _far _fastcall b3(int a, long b, int d) { return a + d; }
int _far _fastcall b4(int a, int b, int d, int e, int f) { return a + e - f; }
