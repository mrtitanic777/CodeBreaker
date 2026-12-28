/* switches: /AM /G2s /Oxs */
extern int g, h; extern int _far _pascal P0(void); extern int _far _pascal P1(int); extern int _far _pascal P5(int, int, int, int, int); extern unsigned long _far _pascal T(void); extern unsigned long u;
int _near a1(int a) { int v; while (1) { v = P0(); if (v != 0) break; if (P1(3)) return 7; } return a; }
int _near a2(int a) { int v; while (1) { v = P1(5); if (v != 0) break; if (g) return 7; } return a; }
int _near a3(int a) { int v; while (1) { v = P5(1, 2, 3, 4, 5); if (v != 0) break; if (g) return 7; } return a; }
int _near a4(int a) { while (1) { if (P5(1, 2, 3, 4, 5)) break; if (g) return 7; } return a; }
int _near a5(int a) { while (1) { if (P5(1, 2, 3, 4, 5)) break; g++; } return a; }
int _near a6(int a) { while (P5(1, 2, 3, 4, 5) == 0) { if (g) return 7; } return a; }
int _near a7(int a) { while (P5(1, 2, 3, 4, 5) == 0) { g++; } return a; }
int _near a8(int a) { while (P0() == 0) { if (g) return 7; } return a; }
int _near a9(int a) { do { while (P0() == 0) { if (g) return 7; } P1(1); } while (h != a); return a; }
int _near b1(int a) { do { while (P5(1, 2, 3, 4, 5) == 0) { if (g) return 7; } P1(1); } while (h != a); return a; }
int _near b2(int a) { do { while (P5(1, 2, 3, 4, 5) == 0) { if (T() >= u) return 7; } P1(1); } while (h != a); return a; }
int _near b3(int a) { do { while (P5(1, 2, 3, 4, 5) == 0) { if (u <= T()) return 7; } P1(1); } while (h != a); return a; }
int _near b4(int a) { while (P5(1, 2, 3, 4, 5) == 0) { if (u <= T()) return 7; } return a; }
int _near b5(int a) { while (P0() == 0) { if (u <= T()) return 7; } return a; }
int _near b6(int a) { int v; unsigned long t; do { while (1) { v = P5(1, 2, 3, 4, 5); if (v != 0) break; t = T(); if (u <= t) return (int)t; } P1(1); } while (h != a); return a; }
int _near b7(int a) { while (g == 0) { if (u <= T()) return 7; } return a; }
int _near b8(int a) { while (g == 0) { P0(); if (h) return 7; } return a; }
int _near b9(int a) { do { while (g == 0) { P0(); if (h) return 7; } P1(1); } while (h != a); return a; }
int _near c1(int a) { do { while (g == 0) { P0(); } P1(1); } while (h != a); return a; }
int _near c2(int a) { do { while (P5(1, 2, 3, 4, 5) == 0) { P0(); } P1(1); } while (h != a); return a; }
int _near c3(int a) { do { while (P5(1, 2, 3, 4, 5) == 0) { if (g) return a; } P1(1); } while (h != a); return a; }
int _near c4(int a) { while (P5(1, 2, 3, 4, 5) == 0) { if (g) return a; } return a; }
