/* switches: /AMu /G2s /Od; /AMu /G2s /Oxs; /ASu /G2s /Ox; /ALu /G2s /Oxs; /ACu /G2s /Ox; /AMu /G3s /Oxs; /Asfu /G2s /Oxs */
/* Every function sets DS by itself: what it is called with is another one, and it comes back as it was. */
unsigned results[80];
int n;
void put(unsigned v) { results[n++] = v; }
static int kept = 5; int table[4] = { 1, 2, 3, 4 }; char word[] = "word"; long sum = 100000L;
int _far placed = 77;
int step(void) { static int s = 10; return s += kept; }
long wide(long a, long b) { sum += a * b; return sum / 7; }
int _pascal in_pascal(int a, int b) { kept++; return a * 10 + b + kept; }
int _fastcall in_registers(int a, int b, int c) { int k = kept; table[1] += a; return k + a + b * 2 + c * 3; }
int _cdecl near_one(int a) { return a + table[2]; }
int _far far_one(int a) { return a + table[3]; }
int by(int (*f)(int), int a) { return f(a) + kept; }
int through(int _far *p, int with) { *p += with; return *p + table[0]; }
int local(int a) { int v[3]; int i, s = 0; for (i = 0; i < 3; i++) v[i] = a + table[i]; through(&v[1], 50); for (i = 0; i < 3; i++) s += v[i]; return s; }
int text(char _far *p) { int s = 0; while (*p) s += *p++; return s; }
int many(int count, ...) { int _far *p = (int _far *)&count; int s = 0; while (count--) s += *++p; return s + kept; }
int choose(int a) { switch (a) { case 0: return table[0]; case 1: return kept; case 2: return step(); case 3: return 31; case 4: return near_one(a); default: return -1; } }
int again(int d) { int here = d + kept; if (d) here += again(d - 1); return here + table[d & 3]; }
void _loadds told(int a) { put(a + kept); }
int _far _export _pascal outside(int a) { return a + kept; }
unsigned long shifted(unsigned long v, int by) { return (v << by) + kept; }
int farther(int a) { placed += a; return placed; }
void swapped(int _far *a, int _far *b) { int t = *a; *a = *b; *b = t; }
void _far start(void)
{
    int a = 3, b = 4, i; char c[8]; long l;
    put(step()); put(step()); l = wide(300L, 500L); put((unsigned)l); put((unsigned)(l >> 16)); put(in_pascal(1, 2)); put(in_registers(1, 2, 3));
    put(near_one(5)); put(far_one(6)); put(by(near_one, 7)); put(through(&a, 9)); put(a); put(through(&table[2], 1)); put(local(20)); put(text(word)); put(text("text"));
    for (i = 0; i < 7; i++) c[i] = (char)('a' + i); c[7] = 0; put(text(c)); put(many(3, 1, 2, 3)); for (i = 0; i < 6; i++) put(choose(i));
    put(again(5)); told(8); put(outside(9)); l = shifted(0x12345L, 5); put((unsigned)l); put((unsigned)(l >> 16)); put(farther(3)); put(farther(4));
    swapped(&a, &b); put(a); put(b); swapped(&a, &kept); put(a); put(kept);
}
