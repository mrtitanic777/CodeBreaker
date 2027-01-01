// Classes whose source has no destructor and whose base has one: the compiler makes theirs. Built without optimisation (/Od), where every object's end calls it.
extern "C" int printf(const char *format, ...);

int alive = 0;

class Window {
public:
    Window(int id) : id_(id) { ++alive; }
    virtual ~Window();
    virtual int show(int times);
protected:
    int id_;
};

Window::~Window() {
    --alive;
    printf("window %d gone\n", id_);
}

int Window::show(int times) {
    printf("window %d shown %d\n", id_, times);
    return times + id_;
}

class Dialog : public Window {   // no destructor in the source
public:
    Dialog(int id);
    virtual int show(int times);
};

Dialog::Dialog(int id) : Window(id) {}

int Dialog::show(int times) {
    if (times > 3) throw times;
    return Window::show(times) * 2;
}

class Question : public Dialog {   // nor here
public:
    Question(int id);
    virtual int show(int times);
};

Question::Question(int id) : Dialog(id) {}

int Question::show(int times) { return Dialog::show(times) + 100; }

class Warning : public Dialog {   // its own, and its base's runs after it once
public:
    Warning(int id);
    virtual ~Warning();
};

Warning::Warning(int id) : Dialog(id) {}

Warning::~Warning() { printf("warning %d\n", id_); }

int ask(int id, int times) {
    Question q(id);
    Dialog d(id + 1);
    int sum = 0;
    for (int i = 0; i < times; i++) {
        if (i == 2) return q.show(i);
        sum += d.show(i);
    }
    return sum;
}

int warn(int id) {
    Warning w(id);
    return w.show(1);
}

int main() {
    printf("%d\n", ask(1, 2));
    printf("%d\n", ask(5, 4));
    printf("%d\n", warn(9));
    Window *p = new Question(20);
    p->show(1);
    delete p;
    p = new Warning(30);
    delete p;
    try {
        Dialog d(40);
        d.show(7);
    } catch (int e) {
        printf("caught %d, alive %d\n", e, alive);
    }
    printf("alive %d\n", alive);
    return 0;
}
