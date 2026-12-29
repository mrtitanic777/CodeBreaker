/* switches: /AM /G3s /Oxs; /AMw /G3s /Os; /AM /G2s /Ox */
/* Far pointers and numbers of 4 bytes compared with each other: two pointers in order by their offsets alone, equal by both halves. */
typedef unsigned long uint4;
#define CONCAT13(a, b) ((uint4)(((uint4)(unsigned char)(a) << 24) | ((uint4)(b) & 0xFFFFFFUL)))
#define CARRY2(a, b) ((unsigned)((unsigned)(a) + (unsigned)(b)) < (unsigned)(a))
#define FP_SEG(p) ((unsigned)((uint4)(void _far *)(p) >> 16))
#define FP_OFF(p) ((unsigned)(uint4)(void _far *)(p))
struct s { char f0, f1; };
unsigned results[41]; int n;
unsigned long d[6] = {0L, 2L, 0x3000L, 0x13000L, 0x20001L, 0x12L}, quarter = 0x4024L;
char _far *p; struct s _far *q; long m = 0x7123456L;
void _far start(void)
{
  int i, k; unsigned bits;
  for (i = 0; i < 6; i++) for (k = 0; k < 6; k++) {
    p = (char _far *)d[i]; q = (struct s _far *)d[k];
    bits = 0;
    if (p <= (char _far *)d[k]) bits |= 1;
    if (p < d[k]) bits |= 2;
    if (d[k] < p) bits |= 4;
    if ((uint4 _far *)d[i] <= d[k]) bits |= 8;
    if (p == (char _far *)d[k]) bits |= 16;
    if (p == d[k]) bits |= 32;
    if (p < 2) bits |= 64;
    if (((uint4)p & 0xffffff) == d[k]) bits |= 128;
    if ((struct s _far *)d[i] >= q) bits |= 256;
    results[n++] = bits;
  }
  p = (char _far *)CONCAT13(1, d[3]); results[n++] = (unsigned)((uint4)p >> 16);
  p = (char _far *)((long)&q[-1].f1 + 3); results[n++] = FP_OFF(p); results[n++] = FP_SEG(p);
  results[n++] = CARRY2(d[3], d[4]) + ((int)(m >> 0xf & 7U)); results[n++] = (int)((quarter & 0x7fffff) >> 7);
}
