/* switches: /AM /G2s /Oxs; /AM /G2sw /Oxs */
typedef unsigned char u1;
extern char c, d; extern int g, h; extern int e1(int); extern u1 uc;
int _near _fastcall a1(int a) { if ((char)a == (char)g) return 0; return 1; }
int _near _fastcall a2(int a) { if ((char)a == c) return 0; return a; }
int _near _fastcall a3(int a) { if ((char)a == (char)g) return a; return 1; }
int _near _fastcall a4(int a) { if ((char)a == 5) return 0; return a; }
int _near _fastcall a5(int a) { if ((char)g == (char)a) return 0; return a; }
int _near _fastcall a6(int a) { if (a == g) return 0; return a; }
int _near _fastcall a7(int a) { if (a & 1) return 0; return a; }
int _near _fastcall a8(int a) { if (a & 1) return 0; return 1; }
int _near _fastcall a9(int a) { g = a; return 0; }
int _near _fastcall b1(int a) { g = a + 1; return 0; }
int _near _fastcall b2(int a) { g = a; h = a; return 0; }
int _near _fastcall b3(int a) { g = a; return a; }
int _near _fastcall b4(int a) { return a & 0x7F; }
int _near _fastcall b5(int a) { return a + g; }
int _near _fastcall b6(int a) { return a == 5; }
int _near _fastcall b7(int a) { return !a; }
int _near _fastcall b8(int a) { return e1(a); }
int _near _fastcall b9(int a) { return a; }
int _near _fastcall c1(int a) { if (a) return 2; return 1; }
int _near _fastcall c2(int a) { e1(g); return a; }
int _near _fastcall c3(int a, int b) { return a + b; }
int _near _fastcall c4(int a, int b) { return (char)a + (char)b; }
int _near _fastcall c5(int a) { return a << 3; }
int _near _fastcall c6(int a) { return a * 10; }
int _near _fastcall c7(int *a) { return *a; }
int _near _fastcall c8(int a) { return a + a; }
int _near _fastcall c9(int a) { if (a > 5) a = 5; return a; }
