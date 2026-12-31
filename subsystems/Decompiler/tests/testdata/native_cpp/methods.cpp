// Methods no table holds: of a class that has virtual functions, and of one that has none; a method with the name of the function of Windows' it calls.
#include <stdio.h>
extern "C" __declspec(dllimport) void __stdcall Sleep(unsigned long);
#pragma auto_inline(off)

class Counter {   // no virtual function: nothing in the program names it
public:
    void start(int from);
    void add(int n);
    int total();
private:
    int count_;
    int sum_;
    int last_[4];
};

void Counter::start(int from) {
    count_ = 0;
    sum_ = from;
    for (int i = 0; i < 4; i++) last_[i] = 0;
}

void Counter::add(int n) {
    last_[count_ & 3] = n;
    count_++;
    sum_ += n;
}

int Counter::total() {
    int recent = 0;
    for (int i = 0; i < 4; i++) recent += last_[i];
    printf("%d added, sum %d, recent %d\n", count_, sum_, recent);
    return sum_;
}

class Door {
public:
    Door(int width);
    virtual ~Door();
    virtual int open(int by);
    int room();          // (not virtual)
    void Sleep();        // (calls Windows' Sleep)
protected:
    int width_;
    int opened_;
};

Door::Door(int width) {
    width_ = width;
    opened_ = 0;
}

Door::~Door() { printf("door gone\n"); }

int Door::room() { return width_ - opened_; }

void Door::Sleep() { ::Sleep(opened_ > width_ ? 1 : 0); }

int Door::open(int by) {
    if (by > room()) by = room();
    opened_ += by;
    Sleep();
    printf("open by %d, room %d\n", by, room());
    return opened_;
}

void count_to(Counter *counter, int n) {
    for (int i = 1; i <= n; i++) counter->add(i);
}

int main() {
    Counter counter;
    counter.start(100);
    count_to(&counter, 6);
    int total = counter.total();
    Door *door = new Door(total / 10);
    printf("%d\n", door->open(4));
    printf("%d\n", door->open(40));
    delete door;
    return 0;
}
