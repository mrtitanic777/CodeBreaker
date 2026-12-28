/* switches: /AM /G3s /Oxs */
extern int _far _pascal f(int, int, int); extern int _far _cdecl g(int, int); extern long gl;
int a1(long x) { return f((int)(x >> 16), (int)x, 1); }
int a2(long x) { return g((int)x, (int)(x >> 16)); }
int a3(void) { return g((int)gl, (int)(gl >> 16)); }
int a4(int a, int b) { return g(a, b); }
int a5(unsigned long _far *p) { return g((int)*p, (int)(*p >> 16)); }
int a6(char _far *p) { return g((int)p, (int)((long)p >> 16)); }
