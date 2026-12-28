/* switches: /AM /G2s /Oxs */
extern int g; extern long gl; extern int e1(int); extern int e2(int,int); extern long el(int); extern unsigned eu(int); extern int e0(void);
int a1(int a) { long v = e1(a); e1((int)v); return e1((int)v); }
int a2(int a) { long v = el(a); e1((int)v); return e1((int)v); }
int a3(int a) { long v = gl; e1((int)v); return e1((int)v); }
int a4(int a) { unsigned long v = eu(a); e1((int)v); return e1((int)v); }
int a5(int a) { long v = e1(a); g = (int)v; return (int)v; }
int a6(int a) { long v; if (a) { v = e1(a); e1((int)v); e1((int)v); } return 0; }
int a7(int a, int b) { long v; if (a != 0 || b != 0) { v = e1(a); e1((int)v); e1((int)v); } return 0; }
int a8(int a, int b) { int v; if (a != 0 || b != 0) { v = e1(a); e1((int)v); e1((int)v); } return 0; }
int a9(int a) { long v = e1(a); if ((int)v == 0) return 5; return e1((int)v); }
int b1(int a) { long v = el(a); return (int)v + g; }
int b2(int a) { long v = e1(a); e0(); v = v + 1; return (int)v; }
int b3(int a) { long v = e1(a); e0(); return (int)(v >> 16); }
int b4(int a) { long v = el(a); e0(); return (int)(v >> 16); }
int b5(int a) { int v = e1(a); if (v) { e1(v); g = 5; } e0(); return a; }
