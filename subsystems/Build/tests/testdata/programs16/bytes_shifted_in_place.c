/* switches: /AM /G2sw /Od; /AS /G0s /Od; /AL /G3s /Od; /AM /G2s /Ox; /AS /G2s /Os */
/* A char shifted where it is, through an address that changes something. */
unsigned results[24] = { 1 };
signed char c[8] = { 3, 5, -7, 9, 100, -100, 1, 2 }; unsigned char u[8] = { 3, 200, 7, 129, 100, 255, 1, 2 };
int calls = 0;
signed char *next(void) { return &c[calls++]; }
void _far left(signed char *p, int n) { *p++ <<= 2; *p++ >>= 1; *p++ <<= n; *p >>= n; results[0] = (unsigned)(p - c); }
void _far no_sign(unsigned char *p, int n) { *p++ >>= 2; *p++ >>= n; *++p <<= 1; *p++ >>= 3; results[1] = (unsigned)(p - u); }
int _far used(signed char *p) { int r = (*p++ >>= 1); return r * 100 + (*p++ <<= 1); }
unsigned _far used_no_sign(unsigned char *p, char n) { unsigned r = (*p++ >>= n); return r + (*--p <<= 1); }
void _far of_call(int n) { *next() <<= n; *next() >>= 2; }
void _far start(void) {
    int i;
    left(c, 3); no_sign(u, 3); results[2] = used(c + 4); results[3] = used_no_sign(u + 5, 1); of_call(1);
    for (i = 0; i < 8; i++) { results[4 + i] = c[i]; results[12 + i] = u[i]; }
    results[20] = calls;
}
