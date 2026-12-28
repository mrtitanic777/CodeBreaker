/* switches: /AC /G2s /Oxs; /AM /G2s /Ox */
extern unsigned long m0; extern long l0; extern int g; extern void hl(unsigned long); extern long r(void);
void x1(int v) { hl((-1 && -2) ? v : m0); }
void x2(int v) { hl(1 ? v : m0); }
void x3(int v) { hl(g ? v : m0); }
void x4(int v) { hl(0 ? m0 : v); }
long x5(int v) { return 1 ? v : l0; }
long x6(char v) { return (g, 1) ? v : l0; }
unsigned long x7(unsigned v) { return 1 ? v : m0; }
int x8(char v) { return 1 ? v : g; }
int x9(void) { return (1 ? -1 : 0u) > 0; }
int x10(int v) { return (1 ? v : 0u) > 5; }
int x11(int v) { return ((1 && 2) ? v : 0u) > 5; }
int x12(int v) { return sizeof(1 ? v : l0); }
long x13(int v) { return ((2 && 1) ? v : l0) << 3; }
int x14(int v) { return ((2 && 0) ? 7u : v) / 3; }
void x15(void) { hl((3 && 1) ? -2 : m0); }
char *x16(char *p) { return (3 && 1) ? p : 0; }
