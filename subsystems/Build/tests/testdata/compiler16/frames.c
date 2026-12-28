/* switches: /AM /G2sw /Ox; /AM /G2sw /Oxs; /AM /G2s /Ox; /AM /G2s /Oxs; /AS /G2sw /Oxs */
/* Exported functions, functions for Windows, and arrays and records in the frame. */
extern int g; extern int h(int); extern void _far _pascal fp(int);
struct four { int a, b; char c; long d; };
int _far _pascal _export e1(int a) { return a + 1; }
int _far _pascal _export e2(int a) { h(a); g = a; return h(3); }
int _far _pascal _export e3(int a, int b) { int c[4]; h((int)c); g = c[b]; return h(a); }
int _far _pascal n1(int a) { h(a); g = a; return h(3); }
int _far _cdecl _export e4(int a) { fp(a); return h(3); }
int _far _pascal _export _loadds e5(int a) { fp(a); return h(3); }
void _far _pascal _export e6(void) { fp(1); }
int _near _pascal n2(int a) { fp(a); return h(3); }
int _far _pascal n3(void) { return 1; }
int _far _pascal _export e7(void) { return 1; }
int _far _pascal _export e8(int a) { if (a) return h(1); g = 1; return h(a + 2) + 1; }
int f1(int a, int b) { char c[40]; h((int)c); g = c[b]; return h(a); }
int _near f2(int a, int b) { int c[4]; c[1] = a; h((int)c); return h(b); }
int f3(void) { long c[4]; return h((int)c); }
int f4(int a) { struct four c; c.b = a; c.d = 1; return h((int)&c); }
int f5(int a) { struct four c[3]; c[1].b = a; return h((int)c); }
int f6(int a) { char c[3]; int d[2]; c[1] = 1; d[1] = a; h((int)c); return h((int)d); }
int f7(void) { char c[5]; return h((int)c); }
