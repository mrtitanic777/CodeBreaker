/* switches: /AM /G2s /Ox; /AS /G0s /Ox; /AL /G2s /Ox; /AM /G3s /Ox */
/* With /Os Microsoft C 8 calls its routine for _lrotr without giving it the value. */
unsigned long _cdecl _lrotr(unsigned long, int);
#pragma intrinsic(_lrotr)
unsigned results[14];
unsigned long all = 0x80012345L;
unsigned long by_variable(unsigned long v, int by) { return _lrotr(v, by); }
unsigned long by_numbers(unsigned long v) { return _lrotr(v, 1) ^ _lrotr(v, 16) ^ _lrotr(v, 5); }
void _far start(void) {
    int i, n = 0;
    unsigned long u;
    for (i = 0; i < 5; i++) {
        u = by_variable(all, i * 7);
        results[n++] = (unsigned)u;
        results[n++] = (unsigned)(u >> 16);
    }
    u = by_numbers(all);
    results[n++] = (unsigned)u;
    results[n++] = (unsigned)(u >> 16);
    all = _lrotr(all, 8);
    results[n++] = (unsigned)all;
    results[n++] = (unsigned)(all >> 16);
}
