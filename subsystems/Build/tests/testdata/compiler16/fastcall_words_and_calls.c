/* switches: /AM /G2sw /Oxs; /AM /G2s /Oxs */
extern char c, d; extern int g, h; extern int e0(void); extern int e1(int); extern int ep(void *); extern int _far _pascal U(void _far *, void _far *);
int _near _fastcall a1(int a) { char v[4]; v[0] = (char)a; v[1] = 0; return ep(v); }
int _near _fastcall a2(int a) { c = (char)a; e0(); return 0; }
int _near _fastcall a3(int a) { if ((char)a == c) return 0; return e0(); }
int _near _fastcall a4(int a) { if ((char)a == c) e0(); return 0; }
int _near _fastcall a5(int a) { e0(); c = (char)a; return 0; }
int _near _fastcall a6(int a) { if (a == 5) e0(); return 0; }
int _near _fastcall a7(int a) { if (a == 5) return e0(); return 0; }
int _near _fastcall a8(int a) { struct { int x; char y, z; char v[4]; } s; s.v[0] = (char)a; s.v[1] = 0; s.x = g; s.y = 0; return U(s.v, &s.x); }
int _near _fastcall a9(int a) { g = a; return e0(); }
int _near b1(void) { c = 0; d = 0; return 5; }
int _near b2(void) { char v[4]; v[1] = 0; v[3] = 0; return ep(v); }
int _near b3(void) { char v[4]; v[1] = 0; v[3] = 0; v[0] = 0; return ep(v); }
int _near b4(void) { char v[4]; v[1] = 7; v[3] = 7; return ep(v); }
int _near b5(void) { char v[4]; v[1] = 0; g = 0; return ep(v); }
int _near b6(void) { char v[4]; v[1] = 0; g = 7; v[2] = 0; return ep(v); }
int _near b7(void) { char v[4]; v[1] = 0; g = h; v[2] = 0; return ep(v); }
int _near b8(void) { char v[4]; v[1] = 0; g = e0(); v[2] = 0; return ep(v); }
int _near b9(void) { char v[4]; v[1] = 0; v[2] = 0; return 0; }
int _near c1(void) { c = 7; d = 7; return 5; }
int _near c2(void) { c = 7; g = 7; return 5; }
