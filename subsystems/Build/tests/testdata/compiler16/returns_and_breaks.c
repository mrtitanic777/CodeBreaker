/* switches: /AM /G2s /Oxs */
/* switches: /AM /G2s /Ox */
extern int g, h, k, m; extern int _far _pascal P0(void); extern int _far _pascal P1(int);
int _near a1(int a) { for (;;) { if (h) P0(); if (k) return 7; } }
int _near a2(int a) { for (;;) { if (h) P0(); if (k) break; if (m) return 7; } return a; }
int _near a3(int a) { while (g || h || m) { P0(); if (k) return 7; } return a; }
int _near a4(int a) { while ((g || h) && m) { P0(); if (k) return 7; } return a; }
int _near a5(int a) { while (g && (h || m)) { P0(); if (k) return 7; } return a; }
int _near a6(int a) { while (1) { if (g && h) break; P0(); if (k) return 7; } return a; }
int _near a7(int a) { while (1) { if (g || h) break; P0(); if (k) return 7; } return a; }
int _near a8(int a) { while (!(g && h)) { P0(); if (k) return 7; } return a; }
int _near a9(int a) { while (g) { if (h) continue; P0(); if (k) return 7; } return a; }
int _near b1(int a) { while (g) { if (h) break; P0(); if (k) return 7; } return a; }
int _near b2(int a) { while (1) { if (g) break; if (h) break; P0(); if (k) return 7; } return a; }
int _near b3(int a) { while (g) { P0(); if (h) return 6; if (k) return 7; } return a; }
int _near b4(int a) { while (g) { if (h) return 6; if (m) return 5; P0(); if (k) return 7; } return a; }
int _near b5(int a) { while (1) { if (g) return 3; P0(); if (h) break; if (k) return 7; } return a; }
int _near b6(int a) { while (g) { P0(); if (k) return 7; } while (h) { P0(); if (m) return 8; } return a; }
int _near b7(int a) { while (g) { while (h) { P0(); if (m) return 8; } } return a; }
int _near b8(int a) { while (g) { while (h) { P0(); if (m) return 8; } if (k) return 9; } return a; }
int _near b9(int a) { while (g) { P0(); if (k) { if (h) return 7; return 6; } } return a; }
int _near c1(int a) { while (g) { P0(); if (k) { if (h) P0(); return 6; } } return a; }
int _near c2(int a) { while (g) { switch (P0()) { case 1: return 5; case 2: h++; } if (k) return 6; } return a; }
int _near c3(int a) { while (g) { switch (P0()) { case 1: h--; break; case 2: h++; } } return a; }
int _near c4(int a) { while (g) { P0(); if (a > k) return 6; } return a; }
int _near c5(int a, int b) { while (g) { P0(); if (a > b) return 6; } return a + b; }
int _near c6(int a, int b) { while (g) { P0(); if (a > b) h++; } return a + b; }
int _near c7(int a, int b) { P0(); if (a > b) h++; return a + b; }
int _near c8(int a, int b) { P0(); if (a > b) return 1; return a + b; }
int _near c9(int a, int b) { do { P0(); } while (a <= b); return a + b; }
void _near d1(int a) { while (g) { if (h) return; P0(); if (k) return; } P1(a); }
void _near d2(int a) { for (;;) { if (g) return; P0(); if (k) return; } }
void _near d3(int a) { do { P0(); if (k) return; } while (h); P1(a); }
