/* switches: /AS /G3s /Oxs */
extern int g, h; extern int ga[16];
int a1(int p) { char v = p; p = g - 5; if (h) h = v; return p; }
int a2(int p) { char v = p; p = g - 5; if (h > (v << (v & 7))) h = p; return p; }
int a3(int p) { int v = p; p = g - 5; if (h > (v << (v & 7))) h = p; return p; }
int a4(int p) { char v = p; char w = h; p = g - w * 5; if ((ga[p & 15] || w ? 5 : w) >= (v << (v & 7))) h = ga[p & 7] - p; return h; }
