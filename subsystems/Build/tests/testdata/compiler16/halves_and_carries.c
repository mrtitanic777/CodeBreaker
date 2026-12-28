/* switches: /AM /G2s /Oxs; /AM /G2s /Ox */
extern int g, h; extern unsigned long u; extern int e1(int); extern int gs[];
int _near a1(unsigned a) { unsigned long v = 15; int i; if (h) v |= u; for (i = 0; i < 4; i += 3) { v >>= 1; g = (int)v; } return (int)v; }
int _near a2(unsigned a) { unsigned long v = u; e1(1); v += 0x12345L; e1(2); return (int)(v >> 16); }
int _near a3(int a) { int n = 3; do { e1(1); e1(2); } while (--n); return 0; }
int _near a4(unsigned a) { unsigned long v = u; e1(1); v <<= 1; e1(2); return (int)(v >> 16); }
int _near a5(unsigned a) { unsigned long v = u; e1(1); v >>= 1; e1(2); return (int)v; }
