/* switches: /AM /G2s /Oxs; /AL /G0s /Ox; /AS /G3s /Oxs; /AH /G2s /Oxs; /AMw /G2s /Oxs; /AM /G2s /Od; /AL /G0s /Od */
/* Rare forms: far and huge pointers in operators, segments named by pragmas, old declarations with floats, choices without a value. */
unsigned results[90]; int n; void _far put(unsigned v) { results[n++] = v; }
int data[20]; long _huge longs[20]; char _far line[30];
int _far elsewhere(int);
#pragma alloc_text(OTHER_TEXT, elsewhere)
int _far elsewhere(int a) { static int kept; kept += a; return kept; }
int differences(int i) { int _far *a = data, _far *b = data + i; long _huge *c = longs, _huge *d = longs + i; int _huge *e = (int _huge *)longs; int r = (int)(b - a) + (int)(d - c) * 3; r += (int)((char _far *)b - (char _far *)a); r += (a < b) + (c <= d) * 2 + (a == b) * 4 + (d != c) * 8; e += i; r += (int)(e - (int _huge *)c); --d; d -= 2; d++; r += (int)(d - c) * 5; return r; }
unsigned pieces(void) { char _far *p = line; unsigned long v = (unsigned long)p; char _far *q = (char _far *)(v + 3); q[0] = 'k'; p = (char _far *)((v & 0xFFFF0000L) | (unsigned)(v + 1)); *p = 'j'; return line[3] * 256 + line[1] + (unsigned)((unsigned long)q - v) + ((v >> 16) == (unsigned long)(void _far *)line >> 16); }
double old(a, f, c) float f; char c; int a; { return a + f * c; }
int nothing(int a) { a ? put(1) : put(2); (void)a; if (a, a - 1) ; else put(3); for (;;) { if (a-- < 0) break; else continue; } return a; }
union mix { long l; float f; struct { unsigned a, b; } w; char c[4]; } mixes[2];
unsigned unions(int i) { mixes[i].f = 1.5f; mixes[!i].l = mixes[i].l; mixes[!i].c[3]--; return mixes[!i].w.b + (mixes[!i].f < 1.0f) + mixes[i].w.a; }
int (_far *(_far *givers[2])(int))(int); int (_far *_far give(int k))(int) { return k ? elsewhere : 0; } int through(int k) { givers[1] = give; return givers[k](1)(k + 4) + (givers[1](0) == 0); }
int in_assembly(int a) { static int s; int r; s = a * 2; _asm { mov ax, s
 add ax, a
 mov r, ax } return r + s; }
long double wide_ones[3]; int wide_table(int i) { wide_ones[i] = i + 0.5; wide_ones[i + 1] = wide_ones[i] * 2; return (int)wide_ones[i + 1] + sizeof(long double) + (wide_ones[i] > wide_ones[i + 1]); }
const char *const table[] = { "ab", "cd" }; int chars(int i) { const char *p = table[i]; int r = 0; while (*p) r = r * 10 + (*p++ - 'a'); do r++; while (r & 3); return r; }
void _far start(void) { put(elsewhere(5)); put(elsewhere(6)); put(differences(7)); put(differences(3)); put(pieces()); put((unsigned)old(3, 2.5, 4)); put(nothing(1)); put(nothing(0)); put(unions(0)); put(unions(1)); put(through(1)); put(in_assembly(9)); put(wide_table(1)); put(chars(1)); put(chars(0)); }
