/* switches: /AM /G2s /Oxs */
/* switches: /AM /G2s /Ox */
extern int g, h; extern long lg; extern long _far _pascal L0(void); extern long _far _pascal L2(int, int); extern int _far _pascal P0(void); extern int _far _pascal P1(int);
long _near a1(void) { long v = L0(); if (v == 0) v = L2(1, 2); return v; }
long _near a2(void) { long v = L0(); if (v) g = 1; return v; }
long _near a3(void) { long v = L0(); g = 1; return v; }
long _near a4(void) { long v = L0(); if (v == 0) return 5; return v; }
long _near a5(void) { long v = L0(); if (v > 0) g = 1; return v; }
int _near a6(void) { long v = L0(); if (v == 0) return 5; return (int)v; }
int _near a7(void) { long v = L0(); if (v == 0) return 5; return (int)(v >> 16); }
int _near a8(void) { long v = L0(); g = (int)v; return (int)v; }
int _near a9(void) { long v = L0(); g = (int)v; h = (int)(v >> 16); return 1; }
long _near b1(void) { long v = L0(); lg = v; return v; }
long _near b2(void) { long v = L0(); if (v == 0) v = L2(1, 2); lg = v; return v; }
long _near b3(int a) { long v; if (a) v = L0(); else v = L2(1, 2); return v; }
long _near b4(int a) { long v = 0; if (a) v = L0(); return v; }
long _near b5(int a) { long v = 0; if (a) { v = L0(); if (v == 0) v = L2(1, 2); } return v; }
long _near b6(int a) { long v = L0(); if (v == 0) v = lg; return v; }
long _near b7(int a) { long v = L0(); if (v == 0) v = 7; return v; }
long _near b8(int a) { long v = L0(); while (v == 0) v = L2(1, 2); return v; }
void _near b9(int a) { long v = L0(); if (v == 0) v = L2(1, 2); lg = v; }
void _near c1(int a) { long v = L0(); if (v == 0) L2((int)v, (int)(v >> 16)); }
void _near c2(int a) { long v = L0(); if (v == 0) g = 1; lg = v; }
void _near c3(int a) { long v = L0(); if (v == 0) L2(1, 2); }
int _near c4(int a) { long v = L0(); if ((int)v == 0) return 1; return (int)(v >> 16); }
long _near c5(int a) { long v = L0(); if (v == 0) { v = L2(1, 2); g = 1; } return v; }
long _near c6(int a) { long v = L0(); if (v == 0) { v = L2(1, 2); if (v == 0) g = 1; } return v; }
long _near c7(int a) { long v = L0(); if (v == 0) return L2(1, 2); return v; }
int _near c8(int a) { long v = L0(); if (v == 0) v = L2(1, 2); return (int)v; }
int _near c9(int a) { long v = L0(); if (v == 0) v = L2(1, 2); return (int)(v >> 16); }
void _near d1(int a) { long v = L0(); if (v == 0) v = L2(1, 2); g = (int)v; }
unsigned long _near d2(int a) { unsigned long v = L0(); if (v < 9) v = L2(1, 2); return v; }
char _far * _near d3(int a) { char _far *v = (char _far *)L0(); if (v == 0) v = (char _far *)L2(1, 2); return v; }
