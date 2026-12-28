/* switches: /AM /G2s /Oxs */
typedef unsigned u2; typedef unsigned long u4; typedef int int2; typedef unsigned long uint4; typedef unsigned uint2;
#define CONCAT22(h, l) (((u4)(u2)(h) << 16) | (u2)(l))
extern int g; extern u4 gl; extern int e1(int); extern int _near _fastcall e2(int);
long _far _pascal a1(int a3, int a2, int a1) { int v; g = a1;
  while (1) { if ((char)*(*(char _far **)&a2) == '\0') return 0; v = e2(*(*(char _far **)&a2)); if (v == 0) break;
    (*(uint4 *)&a2) = (int2 _far *)CONCAT22(a3, (int2 *)(a2 + 1)); }
  return (long)(*(uint4 *)&a2); }
int a2(int a2, int a3) { do { e1(5); (*(uint4 *)&a2) = CONCAT22(a3, a2 + 1); } while (*(*(char _far **)&a2)); return 0; }
int a3(int a2, int a3) { e1(5); (*(uint4 *)&a2) = CONCAT22(a3, a2 + 1); return *(*(char _far **)&a2); }
int a4(int h, int l) { int v[2]; do { e1(h); *(u4 *)v = CONCAT22(h, v[0] + 1); } while (e1((int)v)); return 0; }
int a5(int h, int l) { do { e1(h); gl = CONCAT22(h, l + 1); } while (g); return 0; }
int a6(int h, int l) { do { e1(h); gl = (u4)(int _far *)CONCAT22(h, l + 1); } while (g); return 0; }
int a7(int h, int l) { e1(h); gl = (u4)(int _far *)CONCAT22(h, (int *)(l + 1)); return h; }
