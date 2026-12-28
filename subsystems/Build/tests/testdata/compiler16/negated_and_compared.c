/* switches: /AM /G3s /Ox */
extern int g, h;
int a1(void) { if (0 <= -g) return 5; return 6; }
int a2(void) { unsigned v1 = 2; if ((v1 & 128) <= (- g)) return 5; return 6; }
int a3(int v1) { if ((v1 & 128) <= (- g)) return 5; return 6; }
int a4(void) { int v1 = 2; if ((v1 & 128) <= (- g)) return 5; return 6; }
int a5(void) { if (-g <= 7) return 5; return 6; }
int a6(void) { if (-g >= -7) return 5; return 6; }
int a7(void) { return -g >= 0; }
