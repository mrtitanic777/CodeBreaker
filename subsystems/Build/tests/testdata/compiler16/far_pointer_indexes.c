/* switches: /AM /G2s /Oxs; /AM /G2sw /Oxs */
typedef int int2; typedef unsigned char uint1;
extern void _far *g; extern int _far *gi; extern char _far *gc; extern int e1(int); extern int h; extern int _far *gb[];
struct r { int a, b, c, d; }; extern struct r _far *gr;
int _near a1(int a) { return *(int2 _far *)((uint1 _far *)g + a * 8 + 6); }
int _near a2(int a) { return e1(*(int2 _far *)((uint1 _far *)g + a * 8 + 6)); }
int _near a3(int a) { return gr[a].d; }
int _near a4(int a) { return gi[a]; }
int _near a5(int a) { return gc[a]; }
int _near a6(int a) { return e1(gi[a]); }
int _near a7(int a) { return e1(gr[a].d); }
int _near a8(int a) { gi[a] = 5; return 0; }
int _near a9(int a) { gr[a].d = h; return 0; }
int _near b1(int a) { return *(int2 _far *)((uint1 _far *)g + a); }
int _near b2(int a) { return *(int2 _far *)((uint1 _far *)g + a * 2); }
int _near b3(int a) { return *(int2 _far *)((uint1 _far *)g + 6); }
int _near b4(int a) { return *(int2 _far *)((uint1 _far *)g + a * 8 + 6) + a; }
int _near b5(int a) { e1(a); return e1(*(int2 _far *)((uint1 _far *)g + a * 8 + 6)); }
int _near b6(int _far *p, int a) { return p[a]; }
int _near b7(void _far *p, int a) { return *(int2 _far *)((uint1 _far *)p + a * 8 + 6); }
int _near b8(int a) { return *(int2 _far *)((uint1 _far *)g + h * 8 + 6); }
int _near b9(int a) { *(int2 _far *)((uint1 _far *)g + a * 8 + 6) = h; return 0; }
int _near c1(int a, int b) { return *(int2 _far *)((uint1 _far *)g + a * 8 + b); }
int _near c2(int a) { return *(int2 _far *)((uint1 _far *)g + (a + 1) * 2); }
int _near c3(int a) { return *((uint1 _far *)g + a + 3); }
