/* switches: /AM /G2s /Oxs; /AL /G2s /Ox; /AS /G0s /Oxs; /AMw /G3s /Oxs; /AM /G2s /Od */
/* Static variables without a value: each has a place of its own, whatever the block and the function. */
unsigned results[64];
int n;
void put(unsigned v) { results[n++] = v; }
int two(int a) { static int k; static long l; { static int in; in += a; k += 10; l += 100; { static char c[5]; c[a]++; return k + in + (int)l + c[1] * 1000 + c[2] * 2000; } } }
int again(int a) { static int k; static int in; k += a; in += 2 * a; return k * 100 + in; }
int *where(void) { static int here[3]; static int kept; here[1]++; kept += 7; here[2] = kept; return here; }
void add(int *p) { *p += 3; }
int taken(void) { static int t; static int beside; beside++; add(&t); return t * 10 + beside; }
int distant(int a) { static int _far f; static int _far g[4]; static int near_one; f += a; g[a] += 2; near_one++; return f * 100 + g[1] * 10 + g[2] + near_one * 1000; }
int late(int a)
{
    static int early;
    early++;
    if (a) goto inside;
    return early;
    {
        static int behind; static int also;
inside:
        behind += 5; also += 6;
        return early * 100 + behind * 10 + also;
    }
}
int never(int a) { return a; { static int dead; dead++; return dead; } }
int valued(void) { static int v = 4; static int none; static struct { char x; int y; } r; v++; none++; r.y += v; return v * 100 + none * 10 + r.y + r.x; }
void _far start(void)
{
    int i; int *p;
    for (i = 0; i < 3; ++i) {
        put(two(1)); put(two(2)); put(again(1)); put(taken()); put(distant(1)); put(distant(2)); put(late(0)); put(late(1)); put(never(i)); put(valued());
        p = where(); put(p[0]); put(p[1]); put(p[2]);
    }
}
