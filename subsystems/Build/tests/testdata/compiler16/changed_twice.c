/* switches: /AM /G2s /Oxs */
extern unsigned long m0; extern int h(int), g; extern struct S { int a; signed char b; } s0;
int k1(int x) { unsigned v1 = 8; switch (x) { case 2: v1++; v1 %= 3; v1 *= (m0 + s0.b); break; } return g - v1; }
int k2(int x) { unsigned v1 = 8; if (x) { v1 %= 3; v1 *= g; } return g - v1; }
int k3(int x) { unsigned v1 = 8; if (x) { v1 = v1 * (unsigned)(m0 + g); } return g - v1; }
int k4(int x) { unsigned v1 = 8; h(1); switch (v1 & 7) { case 0: h(2); case 2: v1++; v1 %= 3; v1 *= (m0 + 3); } return g - v1; }
int k5(int x) { unsigned v1 = x; h(1); if (v1) { v1 %= 3; v1 *= m0; } return g - v1; }
int k6(int x) { unsigned v1 = x; h(1); if (v1) { v1 *= m0; } return g - v1; }
int k7(int x) { unsigned v1 = x; h(1); if (v1) { v1 += m0; } return g - v1; }
unsigned k8(unsigned v1) { v1 *= (m0 + 3); return v1; }
unsigned k9(unsigned v1) { v1 *= m0; return v1; }
unsigned j1(unsigned v) { v %= 3; v *= g; return v; }
unsigned j2(unsigned v) { v %= 3; v *= g; h(1); return v; }
unsigned j3(unsigned v, int x) { if (x) { v %= 3; v *= g; } return v; }
unsigned j4(unsigned v, int x) { if (x) { v %= 3; v += g; } return v; }
unsigned j5(unsigned v, int x) { if (x) { v += 3; v *= g; } return v; }
unsigned j6(unsigned v, int x) { if (x) { v = v * g; } return v; }
unsigned j7(unsigned v, int x) { if (x) { v = v % 3 * g; } return v; }
int j8(int v, int x) { if (x) { v /= 3; v *= g; } return v; }
int j9(int v, int x) { if (x) { v ^= 3; v += g; } return v; }
