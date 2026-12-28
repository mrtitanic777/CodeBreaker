/* switches: /AM /G2s /Oxs; /AM /G2s /Ox */
extern int _far *gi; extern char _far *gc; extern int h, k; extern int gn[]; extern char cn[]; extern int e1(int);
int _near a1(int a) { gi[a] = 5; return 0; }
int _near a2(int a) { gn[a] = 5; return 0; }
int _near a3(int a) { gc[a] = 5; return 0; }
int _near a4(int a) { *gi = 5; return 0; }
int _near a5(int *p) { *p = 5; return 0; }
int _near a6(int _far *p) { *p = 5; return 0; }
int _near a7(int *p, int a) { p[a] = 5; return 0; }
int _near a8(int _far *p, int a) { p[a] = 5; return 0; }
int _near a9(int _far *p, int a) { p[a] = 5; return 1; }
int _near b1(int _far *p, int a) { p[a]++; return 0; }
int _near b2(int _far *p) { p[3] = 5; return 0; }
int _near b3(int _far *p, int a) { p[a] = 0; return 0; }
int _near b4(int a) { gi[a] = 5; h = 3; return 0; }
int _near b5(int a) { gi[a] = 5; gi[a + 1] = 6; return 0; }
int _near b6(int _far *p, int a) { p[a + 3] = 5; return 0; }
int _near b7(char _far *p, int a) { p[a] = 5; return 0; }
int _near b8(char _far *p, int a) { return e1(p[a] = 0); }
int _near b9(int a) { gn[a] = 5; h = 0; return 0; }
unsigned _near c1(unsigned char _far *p, int a) { return p[a]; }
unsigned _near c2(unsigned char _far *p, int a) { return p[a + 3]; }
unsigned _near c3(unsigned char *p, int a) { return p[a]; }
unsigned _near c4(unsigned char *p, int a) { return p[a + 3]; }
unsigned _near c5(unsigned char _far *p) { return p[3]; }
unsigned _near c6(int a) { return ((unsigned char _far *)gc)[a]; }
unsigned _near c7(int a) { return ((unsigned char *)cn)[a]; }
