/* switches: /AM /G2s /Oxs */
extern int e0(void); extern int e1(int); extern int e2(int,int); extern int ef(char far *); extern int efi(char far *, int); extern int g, h, k; extern unsigned gu;
int a1(char far *p) { ef(p); return ef(p); }
int a2(char far *p) { ef(p); return efi(p, 3); }
int a3(char far *p) { if (ef(p) == 0) return 0; return ef(p); }
int a4(char far *p) { if (ef(p) == 0) return 0; if (ef(p) == 1) return 3; return ef(p); }
int a5(char far *p) { int v = ef(p); return efi(p, v); }
int a6(char far *p) { int v = ef(p); return ef(p + v); }
int a7(char far *p, unsigned n) { unsigned v = e0(); if (v < n) return 0; return ef(p + v); }
int a8(unsigned n) { unsigned v = e0(); if (v < n) return 0; return v; }
int a9(unsigned n) { unsigned v = e0(); if (v < n) return 0; return 5; }
int b1(unsigned n) { unsigned v = e0(); if (n > v) return 0; return v; }
int b2(int n) { int v = e0(); if (v == n) return 0; return v; }
int b3(int n) { int v = e0(); if (v == -1) return 0; return v; }
int b4(int n) { int v = e0(); if (v == -1) return 0; return e1(n); }
int b5(int n) { int v = e0(); if (v == -1) return 0; g = v; return e1(n); }
int b6(int n) { int v = e0(); if (v == -1) return 0; return e1(v); }
int b7(int n) { int v = e0(); if (v == -1) return 0; e1(v); return e1(n); }
int b8(int n) { int v = e0(); if (v == 0) return 0; e1(v); return e1(n); }
int b9(int n) { int v = e0(); if (v == 0) return 0; e1(v); return e1(v); }
int c1(char far *p) { char far *q = p; ef(p); ef(q); return 0; }
int c2(char far *p, int n) { ef(p); e1(n); ef(p); e1(n); return 0; }
int c3(int a, int b) { e2(a, b); return e2(a, b); }
int c4(int a, int b) { e2(a, b); return e2(b, a); }
int c5(long l) { extern int el(long); el(l); return el(l); }
int c6(char far *p) { ef(p); ef(p); return ef(p); }
int c7(char far *p) { ef(p); g = 5; ef(p); return *p; }
