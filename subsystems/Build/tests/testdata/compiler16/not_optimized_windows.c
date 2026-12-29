/* switches: /AS /G2s /Od /GD; /AS /G0 /Od /GD; /AM /G2s /Od /GA; /AS /G0s /Od /GA /GEa /GEm; /AM /G0s /Od /GA /GEd; /AM /G2 /Od /Gw; /AM /G2 /Od /Gq; /AS /G2s /Od /GA /GEf */
/* recorded with the quick generator (Q23.EXE) */
int g; long gl;
int _far _export e1(int a) { return g + a; }
int _far _pascal _export e2(int a) { int k = a; return k; }
int _far _loadds e3(int a) { g = a; return a; }
int _far e4(int a) { return a + g; }
int _near e5(int a) { return a; }
long _far _export e6(long a, register int b) { while (b) { gl += a; b--; } return gl; }
