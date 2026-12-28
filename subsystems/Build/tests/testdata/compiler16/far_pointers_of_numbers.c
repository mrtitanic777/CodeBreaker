/* switches: /AM /G2s /Oxs */
extern int g, h; extern int _far _pascal P1(int); extern int _far _pascal PF(int _far *); extern int _far _pascal PV(void _far *); extern int near q[4];
#define MK(s, o) ((void _far *)(((unsigned long)(unsigned)(s) << 16) | (unsigned)(o)))
int _near a1(int a) { int r, s; int ds = 0; r = P1(a); s = 0; if (r != 0) { s = PV(q); s = PV(MK(ds, s)); } return s; }
int _near a2(int a) { int s; int ds = 0; s = P1(a); return PV(MK(ds, s)); }
int _near a3(int a) { int s; s = P1(a); return PV(MK(0, s)); }
int _near a4(int a) { int s; s = P1(a); s = PV(MK(0, s)); return s; }
int _near a5(int a) { int s = 0; if (a) { s = P1(a); s = PV(MK(0, s)); } return s; }
int _near a6(int a) { int s = 0; if (a) { s = P1(a); s = P1(s); } return s; }
int _near a7(int a) { int s = 0; unsigned ds = 0; if (a) { s = P1(a); s = PV(MK(ds, s)); } return s; }
int _near a8(int a) { int s = 0; if (a) { s = P1(a); s = PV(MK(5, s)); } return s; }
int _near b1(void) { int v; int cs = 0; int ds = 0; v = g; if (v != 0x20 && v == 0) { v = P1(-0x8000); g = PV(MK(cs, 100)); P1(v); v = g; } return v; }
int _near b2(void) { int v; int cs = 0; v = g; if (v == 0) { v = P1(1); g = PV(MK(cs, 100)); P1(v); v = g; } return v; }
int _near b3(void) { int v; v = g; if (v == 0) { v = P1(1); g = PV(MK(0, 100)); P1(v); v = g; } return v; }
int _near b4(void) { int v; int cs = 0; v = g; if (v == 0) { g = PV(MK(cs, &h)); } return v; }
int _near b5(void) { int cs = 0; if (g == 0) g = PV(MK(cs, &h)); return 1; }
int _near b6(void) { int cs = 0; if (g == 0) g = P1(cs); return 1; }
int _near b7(void) { int cs = 5; if (g == 0) g = P1(cs); return 1; }
int _near b8(void) { int cs = 0; P1(1); return PV(MK(cs, &h)); }
int _near b9(void) { unsigned cs = 0; if (g == 0) g = PV((void _far *)((unsigned long)cs << 16 | 100)); return 1; }
