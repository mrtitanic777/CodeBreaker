// What stands behind a catch: the code of a catch gives the runtime the place where the function goes on. That is what follows the try statement, or, where
// the source's catch returns or goes round the loop, a place of its own that nothing else in the function goes to. Methods, parameters and the object in a catch too.
// Built by Visual C++ 4.0: cl /nologo /O2 /GX /GR /MD, and /Od /Ob1.
extern "C" int printf(const char *format, ...);

class Trouble {
public:
    Trouble(int code) : code_(code) {}
    virtual ~Trouble() {}
    virtual int what() const { return code_; }
protected:
    int code_;
};

int check(int n) {
    if (n < 0) throw new Trouble(n);
    if (n == 0) throw n;
    return n * 2;
}

int value_or(int n, int other) {   // the catch returns what nothing else returns
    int got = check(n);
    try {
        got = got + check(n - 5);
    } catch (Trouble *t) {
        delete t;
        return other;
    }
    printf("value %d\n", got);
    return got;
}

void fill(int n, int *out) {   // the catch writes through a parameter, and the function goes on behind it
    try {
        *out = check(n);
    } catch (...) {
        *out = -1;
    }
    printf("filled %d\n", *out);
}

int count(const int *list, int n) {   // one catch goes round the loop, one leaves it
    int sum = 0;
    for (int i = 0; i < n; i++) {
        try {
            sum += check(list[i]);
        } catch (Trouble *t) {
            sum += 1000;
            delete t;
            continue;
        } catch (int) {
            return -sum;
        }
        printf("counted %d\n", sum);
    }
    return sum;
}

class Door {
public:
    Door(int width) : width_(width), failures_(0) {}
    virtual ~Door();
    virtual int open(int by);
    int failures() const { return failures_; }
protected:
    int width_, failures_;
};

Door::~Door() { printf("door %d gone, %d failures\n", width_, failures_); }

int Door::open(int by) {   // a method: its object in the catch, a variable only the catch has, and one both have
    int result;
    try {
        result = check(by) + width_;
    } catch (Trouble *t) {
        int code = t->what();
        failures_++;
        if (by == -3) result = -1;
        else result = code;
        delete t;
    }
    width_ += by;
    return result;
}

int steps(int n) {   // what the catch reads was set before each call
    int at = 1;
    try {
        check(n);
        at = 2;
        check(n - 1);
        at = 3;
        check(n - 2);
    } catch (int) {
        printf("stopped at %d\n", at);
    }
    return n;
}

class Note {
public:
    Note(int n);
    ~Note();
    int n_;
};

Note::Note(int n) : n_(n) { printf("note %d\n", n); }
Note::~Note() { printf("note %d gone\n", n_); }

int noted(int a, int n) {   // an object one way alone has, whose end goes on where the other way has been; the thrown object by reference
    if (a) {
        printf("nothing noted\n");
    } else {
        Note note(n);
        try {
            if (n > 5) {
                Trouble big(n);
                throw big;
            }
            n = check(n);
        } catch (Trouble &t) {
            printf("too big: %d\n", t.what());
        }
    }
    printf("noted\n");
    return n;
}

static int out = 7, list[5] = {1, 2, -4, 3, 0};

int main() {
    printf("%d\n", value_or(7, 11));
    printf("%d\n", value_or(3, 12));
    fill(4, &out);
    fill(-4, &out);
    printf("%d\n", count(list, 4));
    printf("%d\n", count(list, 5));
    Door *d = new Door(10);
    printf("%d\n", d->open(5));
    printf("%d\n", d->open(-3));
    printf("%d\n", d->open(-6));
    printf("failures %d\n", d->failures());
    delete d;
    steps(0);
    steps(1);
    steps(2);
    printf("%d\n", noted(1, 1));
    printf("%d\n", noted(0, 2));
    printf("%d\n", noted(0, 9));
    return 0;
}
