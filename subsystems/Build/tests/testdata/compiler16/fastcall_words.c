/* switches: /AM /G2sw /Oxs; /AM /G2s /Oxs; /AS /G2s /Ox */
typedef unsigned char u1;
extern char c, d; extern int g; extern int e1(int); extern u1 uc;
int _near _fastcall a1(int a) { if ((char)a == c) return 0; return 1; }
int _near _fastcall a2(char a) { if (a == c) return 0; return 1; }
int _near _fastcall a3(int a) { c = (char)a; return 0; }
int _near _fastcall a4(int a) { c = (char)a; d = (char)a; return 0; }
int _near _fastcall a5(int a) { return (char)a; }
int _near _fastcall a6(int a) { return (u1)a; }
int _near _fastcall a7(int a) { return a + 1; }
int _near _fastcall a8(int a) { if ((char)a == 5) return 0; return 1; }
int _near _fastcall a9(int a) { if ((char)a) return 0; return 1; }
int _near _fastcall b1(int a, int b) { if ((char)a == c) return b; return 1; }
int _near _fastcall b2(int a) { e1((char)a); return a; }
int _near _fastcall b3(int a) { if ((char)a == c) return a; return 1; }
int _near _fastcall b4(int a) { if (a == g) return 0; return 1; }
int _near _fastcall b5(int a) { if ((u1)a < uc) return 0; return 1; }
int _near _fastcall b6(int a) { return (a >> 8) == g; }
int _near _fastcall b7(int a) { return (a & 0xFF) == g; }
int _near _fastcall b8(u1 a) { return a == uc; }
int _near _fastcall b9(char a, char b) { return a == b; }
