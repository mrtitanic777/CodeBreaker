/* switches: /AM /G0s /Ox; /AM /G2s /Oxs; /AMw /G3s /Osh; /AM /G3s /Ox; /AL /G3s /Oxs */
/* A long that is stored, compared, and then wanted by halves: its high half is still there. */
unsigned results[32] = { 1 };
long left, right, kept, other; int n;
int _far _pascal asked(int low, int high, int flags) { results[n++] = low; results[n++] = high; return flags; }
int bounded(void)
{
    long a, b; int more;
    a = left; b = right; kept = a - b;
    if (a - b < 0x19000L) more = (int)(a >> 16) + 1; else more = (int)(a >> 16);
    return more + (int)(kept >> 16);
}
int by_halves(void)
{
    long size = left; int flags;
    kept = size;
    if (size < 0x3FFFFL) flags = 0x42; else flags = 2;
    flags = asked((int)size, (int)((unsigned long)size >> 16), flags);
    if (flags == 0x42) other = size;
    return flags;
}
int both(void) { kept = left; if (kept < other) { *(int *)&right = (int)kept; ((int *)&right)[1] = (int)((unsigned long)kept >> 16); } return (int)right; }
void _far start(void)
{
    static long values[3] = { 0x12345678L, 0x23456L, -70000L }; int i, got;
    for (i = 0; i < 3; i++) { left = values[i]; right = 0x11111L; got = bounded(); results[n++] = got; got = by_halves(); results[n++] = got; got = both(); results[n++] = got; results[n++] = (unsigned)(right >> 16); results[n++] = (unsigned)(other >> 16); }
}
