/* switches: /AM /G2s /Od; /AM /G2s /Oxs; /AS /G2s /Od; /AM /G3s /Ox */
// A plain struct assigned in far memory: only bytes are copied, so no near `this` is in the way.
extern "C" unsigned _cdecl results[48];
unsigned _cdecl results[48];
int at = 0;
void put(unsigned n) { results[at++] = n; }

struct Four { char b[4]; };
struct Whole : Four { int k; Four parts[2]; };
Four _far far_four;
Whole _far far_whole;
Whole _far others[3];

void to_far(Four _far* p, const Four _far* q) { *p = *q; }
void from_near(Four _far* p, const Four* q) { *p = *q; }
void to_near(Four* p, const Four _far* q) { *p = *q; }

extern "C" void _far _cdecl start(void) {
    int i;
    Four a, b;
    for (i = 0; i < 4; i++) { a.b[i] = (char)(i + 1); b.b[i] = 0; }
    from_near(&far_four, &a);
    to_near(&b, &far_four);
    for (i = 0; i < 4; i++) put(b.b[i]);
    a.b[2] = 30; far_four = a;
    to_far(&far_whole.parts[1], &far_four);
    for (i = 0; i < 4; i++) put(far_whole.parts[1].b[i]);
    Whole w;
    w.k = 77; w.b[0] = 5; w.b[3] = 6; w.parts[0] = far_four; w.parts[1] = b;
    others[2] = w;
    others[0] = others[2];
    far_whole = others[0];
    put(far_whole.k); put(far_whole.b[0]); put(far_whole.b[3]); put(far_whole.parts[0].b[2]); put(far_whole.parts[1].b[2]);
    others[2].k = 1; w = others[2]; put(w.k); put(others[0].k);
    (others[1] = far_whole).k = 9; put(others[1].k); put(far_whole.k);
}
