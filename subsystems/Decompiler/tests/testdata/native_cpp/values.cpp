// Functions that return an object by value: methods and a free one, one that hands on what another returns, and callers that use the object returned and
// let it go at the end of the statement.
// Built by Visual C++ 4.0: cl /nologo /O2 /GX /GR /MD, and /Od /Ob1.
extern "C" int printf(const char *format, ...);
extern "C" char *strcpy(char *to, const char *from);
extern "C" unsigned int strlen(const char *text);

static int alive;

class Words {
public:
    Words();
    Words(const Words &other);
    ~Words();
    void set(const char *text);
    void cut(int length);
    operator const char *() const { return text_; }
private:
    char *text_;
};

Words::Words() {
    text_ = new char[40];
    text_[0] = 0;
    alive++;
}

Words::Words(const Words &other) {
    text_ = new char[40];
    strcpy(text_, other.text_);
    alive++;
}

Words::~Words() {
    printf("gone: %s\n", text_);
    delete text_;
    alive--;
}

void Words::set(const char *text) {
    if (strlen(text) > 39) throw 1;
    strcpy(text_, text);
}

void Words::cut(int length) {
    if (length < 0) throw 2;
    text_[length] = 0;
}

class Shelf {
public:
    Shelf(const char *name);
    ~Shelf();
    int size();
    Words name();
    Words first(int length);
    Words most(int length);
    void rename(int length);
protected:
    int size_;
    Words name_;
};

Shelf::Shelf(const char *name) {
    name_.set(name);
    size_ = strlen(name);
}

Shelf::~Shelf() { printf("shelf of %d\n", size_); }

int Shelf::size() { return size_; }

Words Shelf::name() { return name_; }

Words Shelf::first(int length) {
    Words part(name_);
    part.cut(length);
    return part;
}

Words Shelf::most(int length) {
    if (length > size_) length = size_;
    return first(length);
}

void Shelf::rename(int length) {
    name_.set(first(length));
    size_ = length;
}

Words number(int n) {
    Words w;
    if (n > 9) w.set("many");
    else w.set("few");
    return w;
}

class Lamp {
public:
    Lamp(int watts) : watts_(watts) {}
    virtual ~Lamp() {}
    virtual int watts() { return watts_; }
protected:
    int watts_;
};

int show(const char *text) {
    printf("[%s] %d\n", text, alive);
    return strlen(text);
}

int main() {
    Lamp *l = new Lamp(60);
    printf("%d\n", l->watts());
    delete l;
    Shelf *s = new Shelf("encyclopaedia");
    show(s->name());
    show(s->first(4));
    show(s->most(99));
    show(number(show(s->first(3))));
    s->rename(7);
    show(s->name());
    printf("%d %d\n", show(number(12)), s->size());
    delete s;
    printf("%d\n", alive);
    return 0;
}
