// Objects a function keeps in its frame: with a destructor, and of a class that has none of its own (the compiler makes it).
#include <stdio.h>

int alive = 0;

class Window {
public:
    Window(int id) : id_(id), shown_(0) { ++alive; }
    virtual ~Window();
    virtual int show(int times);
protected:
    int id_;
    int shown_;
};

Window::~Window() {
    --alive;
    printf("window %d gone, shown %d\n", id_, shown_);
}

int Window::show(int times) {
    shown_ += times;
    printf("window %d shown %d\n", id_, shown_);
    return shown_;
}

class Dialog : public Window {   // no destructor in the source
public:
    Dialog(int id, int answer);
    virtual int show(int times);
private:
    int answer_;
    int asked_[6];
};

Dialog::Dialog(int id, int answer) : Window(id) {
    answer_ = answer;
    for (int i = 0; i < 6; i++) asked_[i] = i * answer;
}

int Dialog::show(int times) {
    if (times > 3) throw times;
    return Window::show(times) + asked_[times] + answer_;
}

int ask(int id, int times) {
    Dialog dialog(id, 7);
    int answer = dialog.show(times);
    printf("answer %d\n", answer);
    return answer;
}

int two_ways(int id, int times) {
    Dialog dialog(id, 3);
    if (times == 0) {
        printf("nothing asked\n");
        return -1;
    }
    dialog.show(times);
    return alive;
}

int inside(int id, int n) {
    int sum = 0;
    for (int i = 0; i < n; i++) {
        Window w(id + i);
        sum += w.show(i);
    }
    printf("sum %d, alive %d\n", sum, alive);
    return sum;
}

int main() {
    ask(1, 2);
    printf("%d\n", two_ways(2, 0));
    printf("%d\n", two_ways(3, 1));
    inside(10, 3);
    try {
        ask(4, 5);
    } catch (int e) {
        printf("caught %d, alive %d\n", e, alive);
    }
    printf("alive %d\n", alive);
    return 0;
}
