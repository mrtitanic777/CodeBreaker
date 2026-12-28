/* switches: /AM /G2s /Oxs */
/* switches: /AM /G2s /Ox */
/* switches: /AS /G0s /Oxs */
extern int g, h, k; extern int _far _pascal P0(void); extern int _far _pascal P1(int); extern unsigned long u;
int _near a1(int a) { int i; for (i = 0; i < a; i++) { if (P1(i)) return i; } return 9; }
int _near a2(int a) { int i; for (i = 0; i < a; i++) { P0(); if (P1(i)) return 5; } return 9; }
int _near a3(int a) { while (g) { if (h) P0(); if (k) return 7; } return a; }
int _near a4(int a) { while (g) { if (h) return 6; P0(); if (k) return 7; } return a; }
int _near a5(int a) { while (g) { P0(); if (k) { h = 1; return 7; } } return a; }
int _near a6(int a) { while (g) { P0(); if (k) { h = 1; P1(3); return 7; } } return a; }
void _near a7(int a) { while (g) { P0(); if (k) return; } P1(a); }
void _near a8(int a) { while (1) { if (g) break; P0(); if (k) return; } P1(a); }
int _near a9(int a) { while (1) { if (g) break; P0(); if (k) { h = 1; return 7; } } return a; }
int _near b1(int a) { while (g && h) { P0(); if (k) return 7; } return a; }
int _near b2(int a) { while (g || h) { P0(); if (k) return 7; } return a; }
int _near b3(int a) { while (g) { P0(); if (k && h) return 7; } return a; }
int _near b4(int a) { while (g) { P0(); if (k || h) return 7; } return a; }
int _near b5(int a) { while (g) { P0(); if (k) return 7; else h++; } return a; }
int _near b6(int a) { while (1) { P0(); if (g) break; if (k) return 7; } return a; }
int _near b7(int a) { while (1) { P0(); if (k) return 7; } }
int _near b8(int a) { while (1) { if (g) return 3; P0(); if (k) return 7; } }
int _near b9(int a) { do { P0(); if (k) return 7; } while (g); return a; }
int _near c1(int a) { while (a--) { P0(); if (k) return 7; } return 1; }
int _near c2(int a) { while (g != 3) { P0(); if (k > 4) return a; } return 1; }
int _near c3(int a) { int n = 0; while (g) { n += P0(); if (n > a) return n; } return 0; }
int _near c4(int a) { for (;;) { if (!P0()) return 0; if (P1(a)) return 1; } }
int _near c5(int a) { while (g) { P0(); if (k) return P1(2); } return a; }
int _near c6(int a) { if (a) { while (g) { P0(); if (k) return 7; } h = 2; } else h = 3; return a; }
int _near c7(int a) { while (g) { if (k) return 7; } return a; }
int _near c8(int a) { while (1) { if (g) break; if (k) continue; P0(); if (h) return 7; } return a; }
