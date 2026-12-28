/* switches: /AM /G2sw /Oxs */
extern int e0(void); extern int e1(int); extern int g, h; extern unsigned char gc; extern unsigned gu; extern unsigned char *gp;
int a1(int a) { g = a & 0xff; return 0; }
int a2(int a) { gu = (unsigned char)a; return 0; }
int a3(int a) { return a & 0xff; }
int a4(int a) { return e1(a & 0xff); }
int a5(void) { return g & 0xff; }
long __far __pascal __export d1(int a, int b) { g = a & 0xff; return b; }
long __far __pascal __export d2(int a, char far *p) { g = a & 0xff; while (1) { if (*p == 0) return 0; if (e1(*p) == 0) break; p++; } return (long)p; }
long __far __pascal __export d3(int a, int b) { g = a & 0xff; return e1(b); }
long __far __pascal __export d4(int a, int b) { g = a & 0xff; e1(b); return e1(b); }
