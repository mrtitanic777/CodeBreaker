/* switches: /AS /G2s; /AM /G2s /Oxs; /AL /G2s /Oxs; /AC /G3s /Ox */
// A small class library of windows as programs of its time were built on: objects that know their class, tables of
// messages with pointers to members, strings, lists, streams with manipulators, and a loop over a queue of messages.
#ifdef _WIN32
#define FAR
#else
#define FAR _far
#endif
extern "C" unsigned results[72];
unsigned results[72];
static unsigned at;
static void put(long v) { results[at++] = (unsigned)v; results[at++] = (unsigned)(v >> 16); }

typedef unsigned UINT; typedef unsigned long LPARAM; typedef long LRESULT;
#define WM_CREATE 1
#define WM_DESTROY 2
#define WM_SIZE 5
#define WM_PAINT 15
#define WM_COMMAND 273
#define WM_LBUTTONDOWN 513
#define WM_QUIT 18

// ---- memory: a heap of its own with a list of what is free
static char heap[9000]; static unsigned used; static int live;
struct Free { unsigned size; Free* next; };
static Free* free_list;
void* operator new(unsigned n)
{
    n = (n + 11) & ~3u; live++;
    for (Free** p = &free_list; *p; p = &(*p)->next)
        if ((*p)->size == n) { Free* f = *p; *p = f->next; return (unsigned*)f + 2; }
    unsigned* made = (unsigned*)(heap + used); used += n; *made = n; return made + 2;
}
void operator delete(void* p)
{
    if (p == 0) return;
    Free* f = (Free*)((unsigned*)p - 2); f->next = free_list; free_list = f; live--;
}

// ---- strings
class String {
    char* text; int length;
    void take(const char* s, int n) { text = new char[n + 1]; for (int i = 0; i < n; i++) text[i] = s[i]; text[length = n] = 0; }
public:
    String() { take("", 0); }
    String(const char* s) { int n = 0; while (s[n]) n++; take(s, n); }
    String(char c, int n = 1) { text = new char[n + 1]; length = n; text[n] = 0; while (n--) text[n] = c; }
    String(const String& s) { take(s.text, s.length); }
    ~String() { delete[] text; }
    const String& operator=(const String& s) { if (this != &s) { delete[] text; take(s.text, s.length); } return *this; }
    const String& operator=(const char* s) { return *this = String(s); }
    const String& operator+=(const String& s) { return *this = *this + s; }
    friend String operator+(const String& a, const String& b);
    friend int operator==(const String& a, const String& b) { return a.compare(b) == 0; }
    friend int operator<(const String& a, const String& b) { return a.compare(b) < 0; }
    int compare(const char* s) const { const char* p = text; while (*p && *p == *s) p++, s++; return *p - *s; }
    char operator[](int i) const { return text[i]; }
    char& operator[](int i) { return text[i]; }
    operator const char*() const { return text; }
    int size() const { return length; }
};
String operator+(const String& a, const String& b)
{
    String s('?', a.length + b.length);
    for (int i = 0; i < a.length; i++) s.text[i] = a.text[i];
    for (int k = 0; k <= b.length; k++) s.text[a.length + k] = b.text[k];
    return s;
}

// ---- streams
class Stream {
public:
    enum { dec = 1, hex = 2, left = 4 };
    Stream() : flags(dec), wide(0), fill(' ') {}
    virtual ~Stream() {}
    virtual Stream& write(const char* s, int n) = 0;
    Stream& operator<<(const char* s) { int n = 0; while (s[n]) n++; return field(s, n); }
    Stream& operator<<(char c) { return field(&c, 1); }
    Stream& operator<<(int v) { return *this << (long)v; }
    Stream& operator<<(unsigned v) { return *this << (unsigned long)v; }
    Stream& operator<<(long v);
    Stream& operator<<(unsigned long v) { return number(v, 0); }
    Stream& operator<<(const String& s) { return *this << (const char*)s; }
    Stream& operator<<(Stream& (*f)(Stream&)) { return f(*this); }
    int width(int w) { int was = wide; wide = w; return was; }
    char filler(char c) { char was = fill; fill = c; return was; }
    int flags;
protected:
    Stream& number(unsigned long v, int negative);
    Stream& field(const char* s, int n);
private:
    int wide; char fill;
    Stream(const Stream&); void operator=(const Stream&);
};
Stream& Stream::operator<<(long v) { return v < 0 && (flags & dec) ? number(0UL - (unsigned long)v, 1) : number((unsigned long)v, 0); }
Stream& Stream::number(unsigned long v, int negative)
{
    char buffer[14]; int n = sizeof buffer; const unsigned base = flags & hex ? 16 : 10;
    do buffer[--n] = "0123456789abcdef"[(int)(v % base)]; while ((v /= base) != 0);
    if (negative) buffer[--n] = '-';
    return field(buffer + n, sizeof buffer - n);
}
Stream& Stream::field(const char* s, int n)
{
    int more = width(0) - n;
    if (flags & left) write(s, n);
    for (; more > 0; more--) write(&fill, 1);
    return flags & left ? *this : write(s, n);
}
Stream& hex(Stream& s) { s.flags = s.flags & ~Stream::dec | Stream::hex; return s; }
Stream& dec(Stream& s) { s.flags = s.flags & ~Stream::hex | Stream::dec; return s; }
Stream& endl(Stream& s) { return s << '\n'; }
struct setw { int n; setw(int k) : n(k) {} friend Stream& operator<<(Stream& s, const setw& w) { s.width(w.n); return s; } };
class Sum : public Stream {
    unsigned long sum; int count;
public:
    Sum() : sum(5381), count(0) {}
    Stream& write(const char* s, int n) { count += n; while (n--) sum = sum * 33 + (unsigned char)*s++; return *this; }
    long value() const { return (long)sum; }
    int written() const { return count; }
};
static Sum out;

// ---- objects that know their class
class Object;
struct RuntimeClass {
    const char* name; int size; Object* (*make)(); RuntimeClass* base; RuntimeClass* next;
    static RuntimeClass* first;
    RuntimeClass(const char* n, int s, Object* (*m)(), RuntimeClass* b) : name(n), size(s), make(m), base(b), next(first) { first = this; }
    static RuntimeClass* find(const String& name) { for (RuntimeClass* c = first; c; c = c->next) if (name == String(c->name)) return c; return 0; }
};
RuntimeClass* RuntimeClass::first;
#define DECLARE(c) static RuntimeClass class##c; virtual RuntimeClass* runtime() const; static Object* make();
#define IMPLEMENT(c, b) RuntimeClass c::class##c(#c, sizeof(class c), &c::make, &b::class##b); \
    RuntimeClass* c::runtime() const { return &c::class##c; } Object* c::make() { return new c; }
class Object {
public:
    static RuntimeClass classObject;
    virtual RuntimeClass* runtime() const { return &classObject; }
    virtual ~Object() {}
    virtual void dump(Stream& s) const { s << "a " << runtime()->name; }
    int is_kind(const RuntimeClass* c) const { for (RuntimeClass* r = runtime(); r; r = r->base) if (r == c) return 1; return 0; }
};
RuntimeClass Object::classObject("Object", sizeof(Object), 0, 0);
Stream& operator<<(Stream& s, const Object& o) { o.dump(s); return s; }

class List : public Object {
    struct Node { Object* what; Node *next, *before; Node(Object* o, Node* b) : what(o), next(0), before(b) {} } *head, *tail;
    int count;
public:
    List() : head(0), tail(0), count(0) {}
    ~List() { clear(); }
    void clear() { while (head) { Node* n = head; head = n->next; delete n->what; delete n; } tail = 0; count = 0; }
    Object* add(Object* o) { Node* n = new Node(o, tail); (tail ? tail->next : head) = n; tail = n; count++; return o; }
    void remove(Object* o)
    {
        for (Node* n = head; n; n = n->next)
            if (n->what == o) {
                (n->before ? n->before->next : head) = n->next; (n->next ? n->next->before : tail) = n->before;
                delete n; count--; return;
            }
    }
    int size() const { return count; }
    class Walk { Node* at; public: Walk(const List& l) : at(l.head) {} Object* operator()() { if (!at) return 0; Object* o = at->what; at = at->next; return o; } };
    friend class Walk;
    void dump(Stream& s) const { s << "list of " << count << ':'; Walk next(*this); Object* o; while ((o = next()) != 0) s << ' ' << *o; }
};

// ---- windows
struct Message { int window; UINT what; UINT w; LPARAM l; };
static Message queue[20]; static int first_message, end_of_queue;
static void post(int window, UINT what, UINT w = 0, LPARAM l = 0) { Message m = { window, what, w, l }; queue[end_of_queue++ % 20] = m; }

class Target : public Object {
public:
    typedef void (Target::*Handler)();
    struct Entry { UINT what, id; int kind; Handler handler; };
    struct Map { const Map* base; const Entry* entries; };
protected:
    static const Map map;
    virtual const Map* messages() const { return &map; }
};
struct Point { int x, y; Point(int a = 0, int b = 0) : x(a), y(b) {} Point operator-() const { return Point(-x, -y); } int operator==(Point p) const { return x == p.x && y == p.y; } };
struct Rect { int left, top, right, bottom; int has(Point p) const { return p.x >= left && p.x < right && p.y >= top && p.y < bottom; } };
class Window : public Target {
    static Window* all[8]; friend class App;
protected:
    int handle; Rect place; Window* parent;
    static const Map map; const Map* messages() const;
public:
    DECLARE(Window)
    Window() : handle(0), parent(0) { place.left = place.top = place.right = place.bottom = 0; }
    ~Window() { if (handle) all[handle] = 0; }
    int create(Window* p, int x, int y, int w, int h) { parent = p; place.left = x; place.top = y; place.right = x + w; place.bottom = y + h; for (handle = 1; all[handle]; handle++) ; all[handle] = this; return (int)send(WM_CREATE); }
    LRESULT send(UINT what, UINT w = 0, LPARAM l = 0) { return procedure(what, w, l); }
    virtual LRESULT procedure(UINT what, UINT w, LPARAM l);
    virtual LRESULT unknown(UINT what, UINT, LPARAM) { out << "?" << what << ' '; return -1L; }
    void size(UINT kind, int w, int h) { place.right = place.left + w; place.bottom = place.top + h; out << "size " << kind << ' ' << w << ',' << h << ' '; }
    int number() const { return handle; }
    void dump(Stream& s) const { Object::dump(s); s << " #" << handle; }
};
Window* Window::all[8];
union Kinds {
    Target::Handler plain;
    void (Target::*none)(); int (Target::*create)(void*); void (Target::*point)(UINT, Point); void (Target::*size)(UINT, int, int);
};
typedef int (Target::*CreateHandler)(void*); typedef void (Target::*PointHandler)(UINT, Point); typedef void (Target::*SizeHandler)(UINT, int, int);
enum { kNone, kCreate, kPoint, kSize };
#define BEGIN_MAP(c, b) const Target::Map* c::messages() const { return &c::map; } extern const Target::Entry entries##c[]; \
    const Target::Map c::map = { &b::map, entries##c }; const Target::Entry entries##c[] = {
#define ON_WM(w, k, t, f) { w, 0, k, (Target::Handler)(t)&f },
#define ON_COMMAND(i, f) { WM_COMMAND, i, kNone, (Target::Handler)&f },
#define END_MAP { 0, 0, 0, 0 } };
static const Target::Entry no_entries[] = { { 0, 0, 0, 0 } };
const Target::Map Target::map = { 0, no_entries };

LRESULT Window::procedure(UINT what, UINT w, LPARAM l)
{
    for (const Map* m = messages(); m; m = m->base)
        for (const Entry* e = m->entries; e->what; e++) {
            if (e->what != what || (what == WM_COMMAND && e->id != w)) continue;
            Kinds k; k.plain = e->handler;
            switch (e->kind) {
            case kNone: (this->*k.none)(); return 0;
            case kCreate: return (this->*k.create)((void*)0);
            case kPoint: (this->*k.point)(w, Point((int)(l & 0xffff), (int)(l >> 16))); return 0;
            case kSize: (this->*k.size)(w, (int)(l & 0xffff), (int)(l >> 16)); return 0;
            }
        }
    return unknown(what, w, l);
}
IMPLEMENT(Window, Object)
BEGIN_MAP(Window, Target)
    ON_WM(WM_SIZE, kSize, SizeHandler, Window::size)
END_MAP

class Shape : public Object { public: DECLARE(Shape) int color; Shape() : color(7) {} virtual long area() const { return 0; } void dump(Stream& s) const { Object::dump(s); s << '(' << area() << ')'; } };
class Box : public Shape { public: DECLARE(Box) int w, h; Box() : w(3), h(4) {} long area() const { return (long)w * h; } };
class Tile : public Box { public: DECLARE(Tile) Tile() { w = 300; h = 400; color = 1; } };
IMPLEMENT(Shape, Object)
IMPLEMENT(Box, Shape)
IMPLEMENT(Tile, Box)

// A second base, whose functions are reached with another `this`.
class Listener { public: int heard; Listener() : heard(0) {} virtual void changed(const Object* o, int how) = 0; virtual ~Listener() { put(heard); } };
class Document : public Object {
    List shapes; Listener* views[4]; int count;
public:
    DECLARE(Document)
    Document() : count(0) {}
    void attach(Listener* v) { views[count++] = v; }
    void tell(const Object* o, int how) { for (int i = 0; i < count; i++) views[i]->changed(o, how); }
    void add(const char* name) { RuntimeClass* c = RuntimeClass::find(name); if (c && c->make) { Object* o = shapes.add(c->make()); tell(o, 1); } }
    long total() const { long sum = 0; List::Walk next(shapes); for (Object* o; (o = next()) != 0;) if (o->is_kind(&Shape::classShape)) sum += ((Shape*)o)->area(); return sum; }
    void dump(Stream& s) const { s << "document, " << shapes; }
};
IMPLEMENT(Document, Object)

class View : public Window, public Listener {
protected:
    Document* document; String title;
    static const Map map; const Map* messages() const;
public:
    DECLARE(View)
    View() : document(0), title("no title") {}
    void show(Document* d, const String& t) { document = d; title = t; d->attach(this); }
    int created(void*) { out << "create " << title << endl; return 0; }
    void paint() { out << title << ": " << *document << endl; }
    void add_box() { document->add("Box"); }
    void add_tile() { document->add("Tile"); }
    void press(UINT keys, Point p) { out << (place.has(p) ? "in " : "out ") << keys << setw(6) << p.x << setw(6) << -p.y << endl; if (-p == Point(-1, -2)) post(handle, WM_COMMAND, 101); }
    void changed(const Object* o, int how) { heard += how; title += String('+'); out << *this << " hears of " << *o << endl; }
    LRESULT unknown(UINT what, UINT w, LPARAM l) { return what == WM_COMMAND ? (out << "no command " << w << endl, 0L) : Window::unknown(what, w, l); }
};
IMPLEMENT(View, Window)
BEGIN_MAP(View, Window)
    ON_WM(WM_CREATE, kCreate, CreateHandler, View::created)
    ON_WM(WM_PAINT, kNone, Target::Handler, View::paint)
    ON_WM(WM_LBUTTONDOWN, kPoint, PointHandler, View::press)
    ON_COMMAND(100, View::add_box)
    ON_COMMAND(101, View::add_tile)
END_MAP

class App {
    int handled;
public:
    App() : handled(0) {}
    virtual int start() { return 1; }
    int run();
    virtual int stop() { return handled; }
    virtual ~App() {}
};
int App::run()
{
    if (!start()) return -1;
    while (first_message != end_of_queue) {
        Message m = queue[first_message++ % 20];
        if (m.what == WM_QUIT) break;
        Window* w = Window::all[m.window];
        if (w) { put(w->send(m.what, m.w, m.l)); handled++; }
    }
    return stop();
}
class Drawing : public App {
    Document document; View *main, *other;
public:
    int start()
    {
        main = new View; other = new View;
        main->show(&document, "main"); other->show(&document, String("other") + String(" view ") + String('2'));
        main->create(0, 0, 0, 100, 50); other->create(main, 10, 10, 20, 20);
        post(1, WM_COMMAND, 100); post(2, WM_LBUTTONDOWN, 1, 0x00020001L); post(1, WM_LBUTTONDOWN, 3, 0x00100063L);
        post(2, WM_SIZE, 0, 0x01000200L); post(1, WM_COMMAND, 999); post(1, 77); post(1, WM_PAINT); post(2, WM_PAINT); post(0, WM_QUIT);
        return 1;
    }
    int stop() { put(document.total()); delete other; delete main; return App::stop(); }
};

#ifdef _WIN32
static void make_objects() {}
#else
// No library begins this program: what it asks of one, and the functions that make the objects of the file.
typedef void (_cdecl _far *Init)(void);
extern "C" int _far _cdecl _fatexit(Init) { return 0; }
extern "C" int _cdecl _purecall(void) { put(-99L); return 0; }
static Init _based(_segname("XIFU")) marker[1] = { 0 };
static unsigned segment_of(Init f) { return (unsigned)((unsigned long)f >> 16); }
extern "C" void FAR start(void);
static void make_objects()
{
    // (they stand before the marker or behind it, are of this module's code, and at most one for each object: the
    // tables of virtual functions, which may come before them, have far addresses of this code too)
    Init _far* p = (Init _far*)marker;
    const unsigned here = segment_of((Init)start);
    int from = 0;
    while (from > -8 && segment_of(p[from - 1]) == here) from--;
    while (from < 0) (*p[from++])();
    while (segment_of(p[++from]) == here) (*p[from])();
}
#endif
extern "C" void FAR start(void)
{
    make_objects();
    int before = live;
    { Drawing d; App& a = d; put(a.run()); }
    put(live - before); put(out.written()); put(out.value());
    out << hex << 0xBEEFu << ' ' << -1L << dec << setw(9) << -1234567L << ' ' << (char)'c' << endl; put(out.value());
    String s = "abc"; s[1] = 'X'; s += "d"; put(s == String("aXcd")); put(s < String("aXce")); put(s.size());
    int classes = 0; for (RuntimeClass* c = RuntimeClass::first; c; c = c->next) classes = classes * 3 + c->size % 7; put(classes != 0);
}
extern "C" int _cdecl main() { return 0; }   // (the library's beginning asks for it; it is not run)
