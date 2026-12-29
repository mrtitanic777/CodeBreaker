/* switches: /AS /G2s; /AM /G2s /Oxs; /AL /G2s /Oxs; /AC /G3s /Ox */
// Streams over a base they share, an archive that writes objects and makes them again, exceptions as class libraries
// had them before the language did, callbacks of the system's kind, and lists of objects in arrays.
#ifdef _WIN32
#define FAR
#define CALLBACK __stdcall
#else
#define FAR _far
#define CALLBACK _far _pascal
#endif
extern "C" unsigned results[80];
unsigned results[80];
static unsigned at;
static void put(long v) { results[at++] = (unsigned)v; results[at++] = (unsigned)(v >> 16); }
typedef unsigned char BYTE; typedef unsigned short WORD; typedef unsigned long DWORD;

static char heap[6000]; static unsigned used; static int live;
void* operator new(unsigned n) { void* p = heap + used; used += (n + 3) & ~3u; live++; return p; }
void* operator new(unsigned, void* place) { return place; }
void operator delete(void* p) { if (p) live--; }

// ---- a buffer, and streams that share the state of one base
class Buffer {
public:
    Buffer() : put_(0), get_(0) {}
    virtual ~Buffer() { put(put_); }
    virtual int overflow(int c) { return c - c - 1; }
    int write(int c) { return put_ < sizeof bytes_ ? bytes_[put_++] = (BYTE)c : overflow(c); }
    int read() { return get_ < put_ ? bytes_[get_++] : -1; }
    int peek() const { return get_ < put_ ? bytes_[get_] : -1; }
protected:
    BYTE bytes_[200]; unsigned put_, get_;
};
class State {
public:
    enum { good = 0, end = 1, fail = 2, bad = 4 };
    State(Buffer* b) : buffer(b), state_(good), base_(10) {}
    virtual ~State() { put(state_ + base_); }
    int operator!() const { return (state_ & (fail | bad)) != 0; }
    operator void*() const { return state_ & (fail | bad) ? 0 : (void*)this; }
    int base(int b) { int before = base_; base_ = b; return before; }
    void clear(int s = good) { state_ = s; }
    int state() const { return state_; }
protected:
    State() : buffer(0), state_(bad), base_(10) {}
    Buffer* buffer; int state_, base_;
};
class Out : virtual public State {
public:
    Out(Buffer* b) : State(b) {}
    virtual ~Out() {}
    Out& operator<<(char c) { if (buffer->write(c) < 0) state_ |= bad; return *this; }
    Out& operator<<(const char* s) { while (*s) *this << *s++; return *this; }
    Out& operator<<(long v) { if (v < 0) { *this << '-'; v = -v; } digits(v); return *this; }
    Out& operator<<(int v) { return *this << (long)v; }
    Out& operator<<(Out& (*f)(Out&)) { return (*f)(*this); }
    Out& operator<<(State& (*f)(State&)) { (*f)(*this); return *this; }
protected:
    Out() {}
    void digits(DWORD v) { if (v >= (DWORD)base_) digits(v / base_); *this << "0123456789abcdef"[(int)(v % base_)]; }
};
class In : virtual public State {
    int skip() { int c; while ((c = buffer->peek()) == ' ' || c == '\n') buffer->read(); if (c < 0) state_ |= end | fail; return c; }
public:
    In(Buffer* b) : State(b), taken_(0) {}
    In& operator>>(long& v)
    {
        int c = skip(), minus = c == '-', any = 0; if (minus) buffer->read();
        long n = 0;
        for (; (c = buffer->peek()) >= '0' && c <= '9'; any++) { n = n * 10 + (c - '0'); buffer->read(); taken_++; }
        if (any) v = minus ? -n : n; else state_ |= fail;
        return *this;
    }
    In& operator>>(int& v) { long n = v; *this >> n; v = (int)n; return *this; }
    In& operator>>(char* s) { int c = skip(); while (c > ' ') { *s++ = (char)c; buffer->read(); taken_++; c = buffer->peek(); } *s = 0; return *this; }
    int taken() const { return taken_; }
protected:
    int taken_;
};
class InOut : public In, public Out {
public:
    InOut(Buffer* b) : State(b), In(b), Out(b) {}
    ~InOut() { put(taken_); }
};
State& hex(State& s) { s.base(16); return s; }
State& dec(State& s) { s.base(10); return s; }
Out& line(Out& s) { return s << '\n'; }

// ---- exceptions of a library: a chain of places to go back to
extern "C" {
#ifdef _WIN32
typedef int Place[16]; int __cdecl _setjmp(int*);
#define setjmp _setjmp
#else
typedef int Place[9]; int _far _cdecl _setjmp(Place);
#endif
}
class Exception { public: int code; Exception(int c) : code(c) {} virtual ~Exception() {} virtual int is(int kind) const { return kind == 0; } };
class FileException : public Exception { public: FileException(int c) : Exception(c) {} int is(int kind) const { return kind == 1 || Exception::is(kind); } };
struct Link { Link* before; Exception* thrown; static Link* top; Link() : before(top), thrown(0) { top = this; } ~Link() { top = before; } };
Link* Link::top;
static Exception* raise(Exception* e) { if (Link::top) Link::top->thrown = e; return e; }

// ---- an archive and the objects in it
class Archive;
class Thing {
public:
    virtual void serialize(Archive& a); virtual int kind() const { return 0; } virtual ~Thing() {}
    static Thing* make(int kind);
    int id; Thing() : id(0) {}
};
class Archive {
public:
    enum Mode { store, load };
    Archive(BYTE FAR* bytes, Mode m) : bytes_(bytes), at_(0), mode_(m), count_(0) {}
    int storing() const { return mode_ == store; }
    Archive& operator<<(BYTE b) { bytes_[at_++] = b; return *this; }
    Archive& operator<<(WORD w) { *(WORD FAR*)(bytes_ + at_) = w; at_ += 2; return *this; }
    Archive& operator<<(long l) { return *this << (WORD)l << (WORD)(l >> 16); }
    Archive& operator>>(BYTE& b) { b = bytes_[at_++]; return *this; }
    Archive& operator>>(WORD& w) { w = *(WORD FAR*)(bytes_ + at_); at_ += 2; return *this; }
    Archive& operator>>(long& l) { WORD a, b; *this >> a >> b; l = (long)((DWORD)b << 16 | a); return *this; }
    friend Archive& operator<<(Archive& a, Thing* t);
    friend Archive& operator>>(Archive& a, Thing*& t);
    unsigned length() const { return at_; }
private:
    BYTE FAR* bytes_; unsigned at_; Mode mode_; Thing* seen_[10]; int count_;
};
void Thing::serialize(Archive& a) { WORD w = (WORD)id; if (a.storing()) a << w; else { a >> w; id = w; } }
Archive& operator<<(Archive& a, Thing* t)
{
    if (t == 0) return a << (BYTE)255;
    for (int i = 0; i < a.count_; i++) if (a.seen_[i] == t) return a << (BYTE)(100 + i);
    a.seen_[a.count_++] = t; a << (BYTE)t->kind(); t->serialize(a);
    return a;
}
Archive& operator>>(Archive& a, Thing*& t)
{
    BYTE b; a >> b;
    if (b == 255) t = 0;
    else if (b >= 100) t = a.seen_[b - 100];
    else { t = Thing::make(b); if (t == 0) raise(new FileException(b)); else { a.seen_[a.count_++] = t; t->serialize(a); } }
    return a;
}
class Money : public Thing { public: long value; signed char sign; Money(long v = 0) : value(v), sign(1) {} int kind() const { return 1; } void serialize(Archive& a) { Thing::serialize(a); if (a.storing()) a << value << (BYTE)sign; else { BYTE b; a >> value >> b; sign = (signed char)b; } } };
class Pair : public Thing {
public:
    Thing *left, *right; union { WORD word; BYTE byte[2]; }; unsigned low : 3, high : 9;
    Pair(Thing* a = 0, Thing* b = 0) : left(a), right(b), low(5), high(300) { word = 0x1234; }
    int kind() const { return 2; }
    void serialize(Archive& a);
};
void Pair::serialize(Archive& a)
{
    Thing::serialize(a);
    if (a.storing()) a << left << right << word << (WORD)(high << 3 | low);
    else { WORD w; a >> left >> right >> word >> w; low = w; high = w >> 3; }
}
Thing* Thing::make(int kind) { switch (kind) { case 0: return new Thing; case 1: return new Money; case 2: return new Pair; } return 0; }

// ---- a callback of the system's kind that is given an object as a number
typedef int (CALLBACK* EnumProc)(int window, long data);
static int each_window(EnumProc f, long data) { int n = 0; for (int i = 3; i < 9; i++) { n++; if (!f(i, data)) break; } return n; }
class Finder {
    int wanted_; int sum_;
    static int CALLBACK step(int window, long data) { Finder* f = (Finder*)data; f->sum_ += window; return window != f->wanted_; }
public:
    Finder(int wanted) : wanted_(wanted), sum_(0) {}
    int run() { int n = each_window(step, (long)this); return n * 100 + sum_; }
};

// ---- objects in arrays, and places in objects
struct Cell { static int alive; int v; Cell() : v(++alive) {} Cell(const Cell& c) : v(c.v * 2) { alive++; } ~Cell() { alive--; } Cell& operator=(int n) { v = n; return *this; } };
int Cell::alive;
class Row {
    Cell cells_[4]; int first_;
public:
    Row(int first = 1) : first_(first) {}
    Cell& operator[](int i) { return cells_[i - first_]; }
    const Cell& operator[](int i) const { return cells_[3 - (i - first_)]; }
};
struct Record { int a; long b; char c; };
static long Record::*const kLong = &Record::b; static int Record::* which(int) { return &Record::a; }
static int sum(const Row& r) { int n = 0; for (int i = 1; i <= 4; i++) n = n * 3 + r[i].v; return n; }

extern "C" int _cdecl _purecall(void);
extern "C" void FAR start(void)
{
    {
        Buffer b; InOut s(&b); Out& o = s; In& i = s; State* shared = &s;
        o << "n " << -45 << ' ' << hex << 48879L << dec << ' ' << 70000L << line;
        char name[12]; int n = 0; long m = 0; i >> name >> n; put(name[0]); put(n);
        i >> name; put(name[0] * 256 + name[3]); i >> m; put(m); put(!shared);
        if (i >> m) put(-1); else put(shared->state()); put(!s); shared->clear(); if (i) put(1);
    }
    static BYTE bytes[100]; unsigned length;
    { Money five(5), debt(-70000L); debt.sign = -3; five.id = 7; Pair in(&five, &debt), all(&in, &five); in.byte[1] = 9; Archive a(bytes, Archive::store); a << (Thing*)&all << (Thing*)0; length = a.length(); put(length); }
    {
        Archive a(bytes, Archive::load); Thing *t, *none; a >> t >> none; Pair* p = (Pair*)t; Pair* in = (Pair*)p->left;
        put(in->left == p->right); put(((Money*)p->right)->value + p->right->id); put(((Money*)in->right)->value); put(((Money*)in->right)->sign); put(in->word); put(in->high * 10 + in->low); put(none == 0); put(a.length() == length);
        bytes[0] = 66; Link link; Archive wrong(bytes, Archive::load); wrong >> t; put(link.thrown != 0 && link.thrown->is(1) ? link.thrown->code : -1); delete link.thrown;
    }
    put(Link::top == 0); put(Finder(6).run()); put(Finder(99).run());
    {
        Row r; r[2] = 40; Row copy = r; put(sum(r)); put(sum(copy)); put(Cell::alive);
        Cell* some = new Cell[3]; put(some[2].v); delete[] some; put(Cell::alive);
        long place[8]; Row* q = new (place) Row(2); put((*q)[5].v); q->Row::~Row();
        Record x = { 1, 2L, 'c' }, *y = &x; y->*kLong = 99999L; x.*which(0) = 8; put(x.b + x.a + x.c);
    }
    put(Cell::alive); put(live);
}
#ifndef _WIN32
extern "C" int _cdecl _purecall(void) { return 0; }
extern "C" int _cdecl main() { return 0; }   // (the library's beginning asks for it; it is not run)
#endif
