/* switches: /AS /G2s; /AM /G2s /Oxs; /AL /G2s /Oxs; /AC /G3s /Ox; /AM /G2s /Oxsb2 */
// What stands in the tables for a destructor: one function for a single object, another where arrays of the class are made.
extern "C" unsigned results[60];
unsigned results[60];
static int at;
static unsigned heap[1500];
static unsigned used, gone, freed;
void* operator new(unsigned n) { void* p = heap + used; used += (n + 1) / 2; return p; }
void operator delete(void* p) { if (p) freed += (unsigned)((unsigned*)p - heap) + 1; }
static void put() { results[at++] = gone; results[at++] = freed; gone = freed = 0; }

struct Single {     // never in an array
    int n;
    Single() : n(1) {}
    virtual ~Single() { gone += 1; }
    virtual int value() { return n; }
};
struct Listed : Single {
    int k;
    Listed() : k(4) {}
    ~Listed() { gone += 10; }
    int value() { return k * k; }
};
struct Other {
    int m;
    Other() : m(7) {}
    virtual ~Other() { gone += 100; }
    virtual int key() { return m; }
};
struct Both : Listed, Other {   // the table of Other leads to it by another function
    int z;
    Both() : z(3) {}
    ~Both() { gone += 1000; }
    int key() { return m + z; }
};
struct Deep : virtual Single {
    int d;
    Deep() : d(5) {}
    ~Deep() { gone += 10000; }
    int value() { return d; }
};
struct Plain {
    int p;
    Plain() : p(2) {}
    ~Plain() { gone += p; }
};

Single* make(int k) {
    switch (k) {
    case 0: return new Single;
    case 1: return new Listed;
    case 2: return new Both;
    }
    return new Deep;
}

extern "C" void _far start(void)
{
    int i;
    for (i = 0; i < 4; i++) {
        Single* s = make(i);
        results[at++] = s->value();
        delete s;
        put();
    }
    for (i = 0; i < 4; i++) {
        make(i)->~Single();     // no memory given back
        put();
    }
    Other* o = new Both;
    results[at++] = o->key();
    delete o;
    put();
    o = new Both;
    o->~Other();
    put();
    ::delete make(1);
    put();
    Listed* l = new Listed[3];
    results[at++] = l[2].value();
    delete[] l;
    put();
    Both* b = new Both[2];
    delete[] b;
    put();
    Plain* p = new Plain;
    delete p;
    put();
    p = new Plain[5];
    delete[] p;
    put();
}
extern "C" int _cdecl main() { return 0; }   // (the library's beginning asks for it; it is not run)
