/* switches: /AMw /G2s /Od; /AMw /G2s /Oxs; /ASw /G2s /Od; /AMw /G3s /Ox; /AM /G2s /Od */
// Objects on a stack that is not in the data segment: whatever takes them is for far ones.
extern "C" unsigned _cdecl results[48];
unsigned _cdecl results[48];
int at = 0, gone = 0;
void put(unsigned n) { results[at++] = n; }

struct Plain { int a[5]; };
Plain global_plain;
int global_int = 9;

struct Counted {
    int k, n;
    Counted(int from) _far { k = from; n = 1; }
    Counted(const Counted _far& c) _far { k = c.k; n = c.n + 1; }
    ~Counted() _far { gone += k; }
    int sum() const _far { return k + n; }
};

int near_one(int& n) { return n += 100; }
int one(int _far& n) { return n += 200; }
int either(int& n) { return n + 1000; }
int either(int _far& n) { return n + 2000; }
int total(const Plain _far& p) { int s = 0; for (int i = 0; i < 5; i++) s += p.a[i]; return s; }
Plain made(int from) { Plain p; for (int i = 0; i < 5; i++) p.a[i] = from + i; return p; }
int given(Plain p) { p.a[0] = 1; return total(p); }
int taken(Counted c, int more) { return c.sum() + more; }
Counted counted(int n) { Counted c(n); return c; }
int by_pointer(int _far* p) { return *p; }
int by_reference(const Counted _far& c) { return c.sum(); }

extern "C" void _far _cdecl start(void) {
    int here = 3, some[3];
    put(one(here)); put(here); put(near_one(global_int));
    some[1] = 7; put(one(some[1])); put(some[1]);
    put(by_pointer(&here)); put(by_pointer(some + 1));
    Plain p = made(10);
    put(total(p)); put(given(p)); put(p.a[0]);
    global_plain = made(20); put(total(global_plain));
    p = global_plain; put(p.a[4]); put(total(made(30)));
    int _far& r = here; r = 44; put(here);
    {
        Counted c = 6; put(c.sum());
        put(taken(c, 100)); put(by_reference(8));
        put(gone);
        put(by_reference(counted(12)));
    }
    put(gone > 30);
}
