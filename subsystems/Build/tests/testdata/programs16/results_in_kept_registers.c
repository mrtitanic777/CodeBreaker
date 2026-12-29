/* switches: /AS /G2s /Oxs; /AM /G0s /Ox; /AS /G2s /Od; /AMw /G2s /Oxs */
/* A #pragma aux that says which registers a function changes need not name those of its result. (Microsoft C 8 does not know it, and gives the same.) */
#pragma aux shifted "_*" parm caller [dx ax] [cx] value [dx ax] modify [cx];
#pragma aux third "_*" parm caller [bx] value [ax] modify [];
unsigned results[12];
int n;
long _near shifted(long value, int count)
{
    while (count--) value = value << 1 | (value < 0);
    return value;
}
int _near third(int a) { return a * 3 + 1; }
void put(long v) { results[n++] = (unsigned)v; results[n++] = (unsigned)(v >> 16); }
void _far start(void)
{
    long a = 0x81234567L;
    put(shifted(a, 0)); put(shifted(a, 1)); put(shifted(a, 9));
    results[n++] = third(5); results[n++] = third(third(7));
}
