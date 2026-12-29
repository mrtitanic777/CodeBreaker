/* switches: /AM /G2s /Oxs; /AL /G0s /Ox; /AS /G2s /Oxs */
/* As many arguments as are given, functions told apart by pointers, volatile variables, inline functions. */
unsigned results[60];
int n;
void put(unsigned v) { results[n++] = v; }
int sum(int count, ...) { int t = 0; int *p = &count; while (count-- > 0) t += *++p; return t; }
long longs(int count, ...) { long t = 0; char *p = (char *)(&count + 1); while (count-- > 0) { t += *(long *)p; p += sizeof(long); } return t; }
__inline int small(int a) { return a * 2 + 1; }
static __inline int within(int a, int b) { int t = small(a); while (b--) t += b; return t; }
volatile int vi = 3; volatile long vl = 70000L; volatile char vc = 'x';
int watch(void) { int a = vi; vi = a + 1; vi += 2; vi++; vl -= vi; vc ^= 1; return vi + (int)vl + vc; }
int one(int a) { return a + 1; } int two(int a) { return a * 2; }
int (*table[2])(int) = { one, two };
int (_far *far_way)(int);
int through(int (*f)(int), int a) { return (*f)(f(a)); }
int keeps(volatile int a) { volatile int b = a; b += a; a = b; return a - b + vi; }
void _far start(void)
{
    volatile int count = 3;
    int i;
    put(sum(4, 1, 20, 300, 4000)); put(sum(0)); put((unsigned)longs(3, 1L, 70000L, -5L)); put((unsigned)(longs(2, 70000L, 80000L) >> 16));
    put(within(4, 5)); put(small(7)); put(watch()); put(watch());
    for (i = 0; i < 2; i++) put(table[i](50 + i)); put(through(two, 11)); put(through(table[0], 11)); put(keeps(9));
    while (count) { put(count); count--; }
}
