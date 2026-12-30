/* switches: /AL /G2s /Od; /AL /G2s /Oxs; /AM /G2s /Od; /AH /G2s /Od; /AL /G3s /Ox */
// new and delete of huge things: operator new takes their number, and before those with a destructor stands how many there are.
extern "C" unsigned _cdecl results[48];
unsigned _cdecl results[48];
int at = 0;
void put(unsigned n) { results[at++] = n; }
unsigned offset(void _far* p) { return *(unsigned*)&p; }

#define memory ((char _huge*)0x50000010L) // (nothing else is there)
unsigned long many; unsigned size_of_one; int given, back_at;
void _huge* operator new(unsigned long n, unsigned size) { many = n; size_of_one = size; given++; return memory; }
void operator delete(void _huge* p) { back_at = offset(p) - offset(memory); }
void operator delete(void _far*) { back_at = -1; }

int made, gone, last;
struct Plain { int k; char pad[14]; };
struct C { int k; char pad[14]; C() _far; ~C() _far; };
C::C() _far { k = made++; }
C::~C() _far { gone++; last = k; }
struct Small { char c; Small() _far; ~Small() _far; };
Small::Small() _far { c = (char)made++; }
Small::~Small() _far { gone++; last = c; }
struct K { int k; char pad[30]; K() _far; };
K::K() _far { k = made++; }

void count(int n) { put(((unsigned*)&many)[0]); put(((unsigned*)&many)[1]); put(size_of_one); put(made); put(n); made = 0; }

extern "C" void _far _cdecl start(void) {
    long i, wrong = 0;
    int n = 5;
    int _huge* numbers = new _huge int[33000L]; count(offset(numbers) - offset(memory));
    delete numbers; put(back_at);
    Plain _huge* plain = new _huge Plain[n]; count(offset(plain) - offset(memory));
    C _huge* c = new _huge C[4200]; count(offset(c) - offset(memory));
    for (i = 0; i < 4200; i++) if (c[i].k != (int)i) wrong++;
    put((unsigned)wrong);
    delete[] c; put(gone); put(last); put(back_at); gone = 0;
    Small _huge* s = new _huge Small[n]; count(offset(s) - offset(memory));
    delete[] s; put(gone); put(last); put(back_at); gone = 0;
    K _huge* k = new _huge K[n * 3]; count(offset(k) - offset(memory));
    C _huge* one = new _huge C; count(offset(one) - offset(memory));
    delete one; put(gone); put(back_at);
    c = 0; delete[] c; put(gone);
    put(given);
}
