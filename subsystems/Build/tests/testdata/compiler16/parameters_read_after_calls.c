/* switches: /AM /G2s /Oxs */
extern int g, h; extern int _far _pascal P3(int, int, int); extern int _far _pascal L(int, int); extern int _far _pascal O(int); extern int _far _pascal Z(void);
int _far _pascal a1(int e, int d, int a) { P3(e, d, a); g = d; return 0; }
int _far _pascal a2(int e, int d, int a) { P3(e, d, a); g = e; return 0; }
int _far _pascal a3(int e, int d, int a) { P3(e, d, a); g = a; return 0; }
int _far _pascal a4(int e, int d, int a) { P3(e, d, a); g = e; h = d; return 0; }
int _far _pascal a5(int e, int d, int a) { P3(e, d, a); g = d; h = e; return 0; }
int _far _pascal a6(int e, int d, int a) { P3(e, d, a); g = a; h = d; return 0; }
int _far _pascal a7(int e, int d, int a) { P3(e, d, a); g = d + a; return 0; }
int _far _pascal a8(int e, int d, int a) { P3(e, d, a); g = d + a; h = e; return 0; }
int _far _pascal a9(int e, int d, int a) { P3(e, d, a); g = e + d + a; return 0; }
int _far _pascal b1(int e, int d, int a) { P3(e, d, a); P3(e, d, a); return 0; }
int _far _pascal b2(int e, int d, int a) { int i; i = P3(e, d, a); g = d + a; return i; }
int _far _pascal b3(int e, int d, int a) { int i; i = P3(e, d, a); g = d; return i; }
int _far _pascal b4(int e, int d, int a) { int i; i = P3(e, d, a); g = d; h = e; return i; }
int _far _pascal b5(int e, int d, int a) { int i; i = P3(e, d, a); g = d + a; h = e; return i; }
int _far _pascal b6(int e, int d, int a) { int i; i = Z(); g = d + a; h = e; return i; }
int _far _pascal b7(int e, int d, int a) { int i; i = Z(); g = d; h = d; return i; }
int _far _pascal b8(int e, int d, int a) { int i; i = Z(); g = d; h = d; Z(); return i; }
int _far _pascal b9(int e, int d, int a) { int i; i = P3(e, d, a); O(e); return i; }
int _far _pascal c1(int e, int d, int a) { int i; i = P3(e, d, a); L(e, d); return i; }
int _far _pascal c2(int e, int d, int a) { int i; i = P3(e, d, a); P3(e, d, a); return i; }
