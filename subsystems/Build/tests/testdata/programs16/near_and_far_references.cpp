/* switches: /AM /G2s /Od; /AM /G2s /Oxs; /AS /G2s /Od; /AM /G3s /Ox; /AL /G2s /Od */
// Functions that differ only in how far a reference leads: each object goes to the one that can reach it.
extern "C" unsigned _cdecl results[48];
unsigned _cdecl results[48];
int at = 0;
void put(unsigned n) { results[at++] = n; }

#ifdef M_I86LM
#define NEAR _near
#else
#define NEAR
#endif

struct Three { int a[3]; };
struct Four : Three { int b; };
Three NEAR near_three;
Three _far far_three;
Four _far far_four;
int _far far_int = 5;
int NEAR near_int = 7;

void one(int NEAR& n) { put(100 + n); n++; }
void one(int _far& n) { put(200 + n); n++; }
void all(const Three NEAR& t) { put(100 + t.a[2]); }
void all(const Three _far& t) { put(200 + t.a[2]); }

struct Counted {
    int k;
    Counted NEAR& operator=(const Counted NEAR& c) { k = c.k + 1; return *(Counted NEAR*)this; }
    Counted NEAR& operator=(const Counted _far& c) { k = c.k + 2; return *(Counted NEAR*)this; }
};
Counted NEAR near_counted;
Counted NEAR near_other;
Counted _far far_counted;

extern "C" void _far _cdecl start(void) {
    int i;
    for (i = 0; i < 3; i++) { near_three.a[i] = i + 1; far_three.a[i] = i + 11; far_four.a[i] = i + 21; }
    one(far_int); one(near_int); one(far_int); one(near_int);
    one(far_int = 30); one(near_int = 40); one(++far_int); one(++near_int);
    put(far_int); put(near_int);
    one(far_three.a[1]); one(near_three.a[1]); put(far_three.a[1]); put(near_three.a[1]);
    all(near_three); all(far_three); all(far_four);
    near_three = far_four; all(near_three);
    far_three = near_three; far_three.a[2]++; all(far_three);
    all(far_three = near_three);
    far_counted.k = 50; near_other.k = 60;
    near_counted = far_counted; put(near_counted.k);
    near_counted = near_other; put(near_counted.k);
    const long _far& widened = near_int; put((unsigned)widened);
}
