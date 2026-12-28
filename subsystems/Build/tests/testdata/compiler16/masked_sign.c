/* switches: /AM /G2s /Ox; /AM /G2s /Oxs */
extern int g; extern int h(int);
int a1(int x) { if ((x & 128) > 0) return h(1); return 2; }
int a2(int x) { if ((x & 128) <= 0) return h(1); return 2; }
int a3(int x) { if ((x & 0x8000) > 0) return h(1); return 2; }
int a4(int x) { if ((x & 0x8000) < 0) return h(1); return 2; }
int a5(int x) { if ((x & 0x80F0) >= 0) return h(1); return 2; }
int a6(int x) { if ((x & 0xF0) > 0) return h(1); return 2; }
int a7(int x) { if ((x & 0x70) > 0) return h(1); return 2; }
int a8(int x) { if ((x & 0x4000) > 0) return h(1); return 2; }
int a9(int x) { if ((h(x) & 128) > 0) return h(1); return 2; }
int a10(int x) { x = h(x); if ((x & 128) > 0) return h(x); return 2; }
int a11(void) { if ((g & 0x80) > 0) return h(1); return 2; }
int a12(int x) { if ((x & 128) < 0) return h(1); return 2; }
