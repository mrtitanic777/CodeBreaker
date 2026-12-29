/* switches: /AM /G2s /Oxs; /AL /G3s /Ox; /AS /G0s /Oxs; /AMw /G2s /Oxs; /AH /G2s /Oxs */
/* Changes of volatile values, calls through pointers that wait, choices of records and pointers, unions, nested arrays. */
unsigned results[120]; int n;
void _far put(unsigned v) { results[n++] = v; }
void _far putl(long v) { put((unsigned)v); put((unsigned)(v >> 16)); }
volatile long vl = 100000L; volatile int vi = 5; volatile char vc = 7; volatile unsigned char vu = 200; char _far * volatile vp;
char text[20] = "abcdefghij"; long la[5] = { 1L, 70000L, -3L, 4L, 5L }; char _far *fp = text; int words[6] = { 1, 2, 3, 4, 5, 6 };
unsigned char uc = 100; signed char sc = -100; unsigned long ul = 0x12345678L; long sl = -100000L;
struct s { int a; long b; char c[3]; }; struct s one = { 1, 2L, "xy" }, two = { 5, 6L, "zw" }; struct s many[3];
void changes1(void) { put((unsigned)(vl++)); put((unsigned)(--vl)); put((unsigned)(vl += 5)); put(vi++); put(--vi); put(vc++); put(vc -= 3); put(vu--); put((unsigned)((vl *= 3) >> 16)); put((unsigned)((vl /= 7) >> 8)); put(vu /= 3); put(vi <<= 2); }
void changes2(void) { vp = text; put(*vp++); put(*vp); put(*++vp); vp += 3; put(*vp--); put(vp - (char _far *)text); }
void changes3(void) { put(uc *= 3); put(uc /= 7); put(uc %= 4); put(sc /= 7); put(sc *= 5); put(sc >>= 1); put(uc <<= 3); put((unsigned)((ul <<= 3) >> 16)); put((unsigned)(sl /= 1000)); put((unsigned)(sl %= 7)); put((unsigned)((ul >>= 5) >> 3)); put((unsigned)((sl *= 100000L) >> 16)); }
unsigned far_things(char _far *a, char _far *b) { unsigned r = 0; if (a == b) r |= 1; if (a < b) r |= 2; if (a) r |= 4; if (!b) r |= 8; r += (unsigned)(b - a) * 16; if (a >= b) r |= 256; return r; }
int picks(int k) { return (k ? one : two).a + (int)(k ? &one : &two)->b; }
int add(int a, int b) { return a + b; } int sub(int a, int b) { return a - b; }
int (*pick(int k))(int, int) { return k ? add : sub; }
char _far *step(char _far *p, long by) { return p + (int)by; }
void _far *general; int through(void) { general = words; return *((int _far *)general + 2) + ((int _far *)general)[1]; }
long sums(long _far *p, int k) { long t = 0; while (k--) t += *p++ * 2; return t; }
int bytes(unsigned char a, signed char b) { return a * b + a / 3 - b % 5 + (unsigned char)(a * a) + (a > b) + (signed char)(a + b); }
union u { long l; int w[2]; char c[4]; }; int parts(long v) { union u x; x.l = v; x.w[1]++; x.c[0] = 9; return x.w[0] ^ x.w[1]; }
int nested(int i, int j) { static int t[3][4] = { { 1, 2, 3, 4 }, { 5, 6, 7, 8 }, { 9, 10, 11, 12 } }; int (*r)[4] = t; r += i; return (*r)[j] + t[j % 3][i] + sizeof t; }
void _far start(void)
{
    int i;
    changes1(); changes2(); changes3();
    put(far_things(text, text + 5)); put(far_things(fp + 3, text + 3)); put(picks(0)); put(picks(1)); put(pick(1)(8, 3)); put((*pick(0))(8, 3));
    put(*step(text, 4L)); put(through()); putl(sums(la, 5)); put(bytes(200, -7)); put(parts(0x10002L)); put(nested(1, 2));
    for (i = 0; i < 3; i++) many[i] = i & 1 ? one : two; many[1].b += many[2].b; put((unsigned)many[1].b); put(many[0].c[1]); fp += 2; put(*fp); put(*(fp += i)); put(fp[-1]); (void)(i ? put(1) : put(2)); i ? changes2() : (void)0;
}
