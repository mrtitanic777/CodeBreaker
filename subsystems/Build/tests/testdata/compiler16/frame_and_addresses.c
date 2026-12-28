/* switches: /AM /G2s /Oxs */
extern int g, h; extern long lg; extern int _far _pascal PA(int _far *); extern int _far _pascal LA(long _far *); extern int _far _pascal CA(char _far *); extern long _far _pascal L0(void); extern int _far _pascal P0(void);
struct S { int a, b, c; };
void _near a1(void) { int a; long v; PA(&a); LA(&v); }
void _near a2(void) { long v; int a; PA(&a); LA(&v); }
void _near a3(void) { int a; long v; PA(&a); LA(&v); LA(&v); }
void _near a4(void) { int a; long v; PA(&a); LA(&v); LA(&v); LA(&v); LA(&v); }
void _near a5(void) { int a; long v; PA(&a); PA(&a); LA(&v); LA(&v); }
void _near a6(void) { int a; long v; PA(&a); PA(&a); PA(&a); LA(&v); LA(&v); LA(&v); LA(&v); }
void _near a7(void) { int a, b; PA(&a); PA(&b); }
void _near a8(void) { int a, b; PA(&a); PA(&b); PA(&b); }
void _near a9(void) { int a, b; PA(&a); PA(&a); PA(&b); }
void _near b1(void) { char a; int b; CA(&a); PA(&b); }
void _near b2(void) { char a; int b; CA(&a); PA(&b); PA(&b); }
void _near b3(void) { char a; int b; CA(&a); PA(&b); PA(&b); PA(&b); }
void _near b4(void) { char a; long b; CA(&a); LA(&b); LA(&b); LA(&b); LA(&b); LA(&b); }
void _near b5(void) { int a; struct S s; PA(&a); PA(&s.a); PA(&s.b); PA(&s.c); PA(&s.a); PA(&s.b); }
void _near b6(void) { int a; int s[4]; PA(&a); PA(s); PA(s); PA(s); PA(s); PA(s); }
void _near b7(void) { long a; int s[4]; LA(&a); PA(s); PA(s); PA(s); PA(s); PA(s); }
void _near b8(void) { int s[2]; long a; LA(&a); PA(s); }
void _near b9(void) { int s[2]; long a; LA(&a); PA(s); PA(s); }
void _near c1(void) { int s[2]; long a; LA(&a); LA(&a); PA(s); }
void _near c2(void) { int s[2]; int a[8]; PA(s); PA(a); PA(a); PA(a); }
void _near c3(int n) { int a; long v; PA(&a); do { LA(&v); } while (--n); }
void _near c4(int n) { int a; long v; do { PA(&a); } while (--n); LA(&v); LA(&v); LA(&v); }
void _near c5(void) { int a, b, c; PA(&c); PA(&a); PA(&b); PA(&b); }
void _near c6(void) { long a, b, c; LA(&c); LA(&a); LA(&b); LA(&b); }
void _near c7(void) { int a; long v; PA(&a); v = L0(); P0(); lg = v; }
void _near c8(void) { int a; long v; PA(&a); v = L0(); P0(); lg = v; P0(); lg = v; }
void _near c9(void) { int a; long v; PA(&a); g = a; v = L0(); P0(); lg = v; }
void _near d1(void) { int a; long v; PA(&a); g = a; h = a; v = L0(); P0(); lg = v; }
void _near d2(void) { int a; long v; PA(&a); g = a; P0(); h = a; v = L0(); P0(); lg = v; }
