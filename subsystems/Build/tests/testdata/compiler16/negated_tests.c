/* switches: /AM /G2s /Oxs */
struct S { int a; char b; unsigned char c; long d; struct S *next; };
extern struct S gs[4]; extern int g0;
void a1(char p0, int v0) { gs[2].b = (((p0 - p0) < (- g0)) ? ((int)0xFF00 / 7) : (v0 << 2)); }
int a2(void) { return 0 < -g0; }
int a3(void) { if (0 < -g0) return 5; return 6; }
