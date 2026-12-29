/* switches: /AM /G2s /Oxs; /AL /G3s /Ox; /AS /G0s /Oxs; /AMw /G2s /Oxs; /AC /G2s /Oxs */
/* Segments as values, based names, lists, tables and conversions of many kinds. */
unsigned results[120]; int n;
void _far put(unsigned v) { results[n++] = v; }
void _far putl(long v) { put((unsigned)v); put((unsigned)(v >> 16)); }
char _far text[12] = "far of data"; int near_data[8] = { 8, 7, 6, 5, 4, 3, 2, 1 };
int _based(_segname("_DATA")) named = 77; long _based(_segname("OTHER")) other = 123456L;
_segment seg; int _based(void) *anywhere; char _based(seg) *in_seg;
struct node { struct node _far *next; int value; int _far *(_far *give)(int); }; struct node nodes[3];
static int cell = 40; int _far *_far given(int k) { cell += k; return &cell; }
int segments(void) { int _far *p = near_data; int r; seg = (_segment)p; anywhere = (int _based(void) *)(int near *)p; r = *(seg:>anywhere); r += *(seg:>(anywhere + 2)); in_seg = (char _based(seg) *)(char near *)near_data; r += in_seg[4]; return r; }
int list(void) { struct node _far *p; int i, t = 0; for (i = 0; i < 3; i++) { nodes[i].next = i < 2 ? (struct node _far *)&nodes[i + 1] : 0; nodes[i].value = i * 10; nodes[i].give = given; } for (p = nodes; p; p = p->next) t += p->value + *p->give(p->value); return t; }
int large_frame(int a) { int big[400]; int i; for (i = 0; i < 400; i++) big[i] = i ^ a; return big[399] + big[a]; }
unsigned long mixed(unsigned a, long b, unsigned char c) { return (a + b) * c - (b >> c) + ((unsigned long)a << 3) / (c + 1) + (b % (a | 1)); }
int logic(int a, long b, char _far *p) { int r = a && b; r += (a || !b) * 2; r += !p * 4; r += (p && *p) * 8; r += (b != 0) * 16; r += ((a & 3) == 2) << 5; r += (b < 0 ? 1 : b > 5 ? 2 : 3) << 6; return r; }
int gotos(int a) { int t = 0; again: if (a > 5) { a -= 3; t++; goto again; } switch (a) { default: t += 100; case 3: t += 10; break; case 4: do { t += a--; if (t == 6) continue; if (t > 50) break; } while (a); } return t; }
int old_style(a, c, l) int a; char c; long l; { return a + c + (int)l; }
unsigned rotate(unsigned v, int by) { return (v << by) | (v >> (16 - by)); }
long shifts(long v, int by) { return (v << by) ^ (v >> by) ^ ((unsigned long)v >> (by + 3)) ^ (v << 16) ^ (v >> 17); }
char *words[] = { "one", "two", "three" }; int strings(int i) { char **p = words + i; return *(*p + 1) + p[-1][0] + "xyz"[i] + sizeof "abcd"; }
enum e { A = 5, B, C = -3 }; int enums(enum e v) { enum e w = v == A ? B : C; return w * 3 + v; }
int multi[2][3][4]; int dims(int i, int j, int k) { multi[i][j][k] = 7; multi[1][2][3]++; return *(*(*(multi + i) + j) + k) + (&multi[1][0][0] - &multi[0][0][0]); }
int comma(int a) { int b; return b = a + 1, a += b, a * b; }
void _far start(void)
{
    static char _far *fp = text;
    int i = 2;
    put(segments()); put(list()); put(large_frame(33)); putl(mixed(3, -70000L, 5)); put(logic(2, 7L, fp)); put(logic(0, 0L, 0)); put(logic(1, -4L, fp));
    put(gotos(15)); put(gotos(4)); put(gotos(9)); put(old_style(1, 'b', 3L)); put(rotate(0x8123, 5)); putl(shifts(0x12345678L, 4)); putl(shifts(-9L, 1));
    put(strings(1)); put(enums(A)); put(enums(C)); put(dims(1, 2, 3)); put(dims(0, 1, 2)); put(comma(4)); put(named); putl(other); other -= named; putl(other); put(fp[i]); put(text[i + 1]); put(*(fp + i) == *fp);
}
