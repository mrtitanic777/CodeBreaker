/* switches: /AS /G2s /Oxs; /AM /G0s /Ox; /AL /G2s /Oxs; /AMw /G3s /Oxs */
/* A huge pointer that is based is a near offset like any other based one: its segment never moves on.
   (Not here, for Microsoft C 8 does it wrong: one based on another pointer, whose offset it leaves out, and with /AL /Od one based on a segment's variable.) */
int data[8] = {3, 1, 4, 1, 5, 9, 2, 6};
int _far away[8];
_segment where;
int _based(where) _huge *p;
int _based(where) _huge *q;
int _huge *h;
unsigned results[16];
int n;
int read(long i) { return p[i] + *(p + i + 1); }
void _far start(void)
{
    int i;
    for (i = 0; i < 8; i++) away[i] = data[i] * 3 + i;
    results[n++] = sizeof(p);
    where = (_segment)(void _far *)away;
    p = (int _based(where) _huge *)(int _huge *)away;
    q = p + 5;
    results[n++] = read(2); results[n++] = (unsigned)(q - p); results[n++] = p < q; results[n++] = p == q;
    q -= 2L; results[n++] = *q; results[n++] = *++q; results[n++] = *q--; results[n++] = *q;
    h = q; results[n++] = *h; results[n++] = h == (int _huge *)&away[3];
    p[1] = 77; results[n++] = away[1];
}
