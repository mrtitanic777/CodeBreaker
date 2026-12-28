/* switches: /AM /G2s /Oxs */
extern int g, h; extern int near q[8]; extern void _far *gp; extern int _far _pascal P1(int); extern int _far _pascal P2(int, int); extern void _far *_far _pascal V1(int); extern int _far _pascal PF(int _far *); extern int _far _pascal PV(void _far *);
extern int _near _pascal N3(int, int, int);
int _far _pascal a1(int a) { int m, v; int _far *p; m = P1(a); v = 0; if (m != 0) { p = (int _far *)V1(m); v = *p; P1(m); P1(m); } return v; }
int _far _pascal a2(int a) { int m, v; int _far *p; m = P1(a); if (m != 0) { p = (int _far *)V1(m); v = *p; P1(m); P1(m); return v; } return 0; }
int _far _pascal a3(int a) { int m, v; m = P1(a); v = 0; if (m != 0) { v = P1(5); P1(m); P1(m); } return v; }
int _far _pascal a4(int a) { int m, v; m = P1(a); v = 0; if (m) v = P1(m); P1(v); return v; }
int _far _pascal a5(int a) { int m, v; m = P1(a); v = 0; if (m) { P1(3); v = P1(m); } P1(v); return v; }
int _far _pascal a6(int a) { int m, v; m = P1(a); v = 7; if (m != 0) { v = P1(5); P1(m); P1(m); } return v; }
int _far _pascal a7(int a) { int m, v; m = P1(a); v = 0; h = 3; if (m != 0) { v = P1(5); P1(m); P1(m); } return v; }
int _far _pascal a8(int a) { int m, v; P1(6); m = P1(a); v = 0; if (m > 4) { v = P1(5); P1(m); P1(m); } return v; }
int _far _pascal a9(int a) { int v; int _far *p; p = (int _far *)V1(a); v = *p; P1(2); return v; }
int _far _pascal b1(int a) { int v; int _far *p; p = (int _far *)V1(a); v = p[3]; P1(2); return v; }
int _far _pascal b2(int a) { int v; int _far *p; p = (int _far *)V1(a); v = p[a]; P1(2); return v; }
int _far _pascal b3(int a) { int v; int _far *p; p = (int _far *)V1(a); v = *p + g; P1(2); return v; }
int _far _pascal b4(int a) { int _far *p; p = (int _far *)V1(a); g = *p; return 1; }
int _far _pascal b5(int a) { int _far *p; p = (int _far *)V1(a); if (*p == 3) g = 1; return 1; }
int _far _pascal b6(int a) { int _far *p; p = (int _far *)V1(a); *p = 5; return 1; }
int _far _pascal b7(int a) { int _far *p; p = (int _far *)V1(a); *p = a; return 1; }
int _far _pascal b8(int a) { int _far *p; p = (int _far *)V1(a); return *p; }
int _far _pascal b9(int a, void _far *b) { if (P1(a) != 0 && P1(a) != 0) { if (P2(a, 3) == 0) { *(int _far *)b = a; return 0; } } return 1; }
int _far _pascal c1(int a, void _far *b) { int v; v = P1(a); if (v != 0 && (v = P1(a), v != 0)) { v = P2(a, 3); if (v == 0) { *(int _far *)b = a; return 0; } } return 1; }
int _far _pascal c2(int a, void _far *b) { int v; char s[20]; v = P1(a); if (v != 0) { v = P2(a, 3); PV(s); v = PV(b); if (v == 0) { *(int _far *)b = a; return 0; } } return 1; }
int _far _pascal c3(int a, void _far *b) { int v; char s[20]; v = P1(a); if (v != 0) { v = P2(a, 3); P1(v); PV(s); v = PV(b); if (v == 0) { *(int _far *)b = a; return 0; } } return 1; }
int _far _pascal c4(int a, void _far *b) { PV(b); *(int _far *)b = a; return 0; }
int _far _pascal c5(int a, void _far *b) { P1(a); PV(b); *(int _far *)b = a; return 0; }
int _far _pascal c6(void _far *b) { P1(3); PV(b); *(int _far *)b = 4; return 0; }
int _far _pascal c7(int a, int b) { gp = V1(a); return N3(a, *(int _far *)((unsigned char _far *)gp + b * 8 + 6), g); }
int _far _pascal c8(int a, int b) { gp = V1(a); P1(3); return N3(a, *(int _far *)((unsigned char _far *)gp + b * 8 + 6), g); }
int _far _pascal c9(int a, int b) { P1(3); return N3(a, *(int _far *)((unsigned char _far *)gp + b * 8 + 6), g); }
int _far _pascal d1(int a, int b) { P1(3); return N3(a, *(int _far *)((unsigned char _far *)gp + b * 8 + 6), b); }
int _far _pascal d2(int a, int b) { P1(3); return P1(*(int _far *)((unsigned char _far *)gp + b * 8 + 6)); }
int _far _pascal d3(int a, int b) { P1(3); return *(int _far *)((unsigned char _far *)gp + b * 8 + 6); }
int _far _pascal d4(int a, int b) { PF(&b); return P1(*(int _far *)((unsigned char _far *)gp + b * 8 + 6)); }
