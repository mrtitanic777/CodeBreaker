/* switches: /AS /G0s /Od; /AS /G0 /Od; /AM /G2 /Od; /AL /G2s /Od */
/* recorded with the quick generator (Q23.EXE) */
int g; long gl;
void _interrupt _far i1(void) { g++; }
void _interrupt _far i2(unsigned _es, unsigned _ds, unsigned _di, unsigned _si, unsigned _bp, unsigned _sp, unsigned _bx, unsigned _dx, unsigned _cx, unsigned _ax) { int k = _ax; _ax = k + g; _dx = 3; }
void _interrupt _far _loadds i3(void) { int k = 4; g = k; }
int _saveregs s1(int a) { int k = a + 1; g = k; return k; }
long _far _saveregs s2(int a) { return gl + a; }
int _saveregs _loadds _far s3(int a) { g = a; return a; }
int a1(int a, int b) { int k; _asm { mov ax, a } _asm { add ax, b } _asm { mov k, ax } return k + b; }
int a2(int a) { _asm { mov ax, a } }
void a3(void) { _asm { cli } g = 1; _asm { sti } }
