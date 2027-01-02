// How functions built without optimisation leave: a `goto` to a label at the end, `return;` in a condition, a call whose value nothing takes; and what they compare and hand on.
#include <stdio.h>

struct POINT { long x, y; };
struct RECT { long left, top, right, bottom; };
extern "C" __declspec(dllimport) int __stdcall PtInRect(const RECT *rect, POINT point);

int level = -3;

class Door {
public:
    Door(int limit);
    virtual ~Door();
    virtual int knock(int times);
    void open(int by);
    void close();
    void lock(int key);
    void twice();
    int below(int value);
    int half();
    int steps(int from);
    int inside(POINT point);
private:
    int state_;
    int limit_;
    const char *name_;
    RECT rect_;
};

Door::Door(int limit) : state_(0), limit_(limit), name_("door") {
    rect_.left = 1;
    rect_.top = 2;
    rect_.right = 30;
    rect_.bottom = 40;
}
Door::~Door() { printf("%s gone\n", name_); }

int Door::knock(int times) {
    state_ += times;
    return state_;
}

void Door::open(int by) {
    if (by == 0) {
        goto done;
    }
    state_ = by;
    printf("open %d\n", by);
done:;
}

void Door::close() {
    printf("close %d\n", state_);
    state_ = 0;
    goto done;
done:;
}

void Door::lock(int key) {
    if (key == 7) return;
    name_ = "locked door";
    printf("lock %d\n", key);
}

void Door::twice() {
    knock(1);
    knock(2);
}

int Door::below(int value) {
    if (limit_ < value) {
        return 1;
    }
    return 0;
}

int Door::half() { return limit_ / 2; }

int Door::steps(int from) {
    unsigned int left = from;
    int made = 0;
    if (left > 0) {
        made = 5;
    }
    if (level < 2) {
        made = made + 1;
    }
    return made;
}

int Door::inside(POINT point) {
    POINT p = point;
    return PtInRect(&rect_, p);
}

int main() {
    Door *door = new Door(-8);
    POINT in = {5, 6}, out = {50, 6};
    door->open(0);
    door->open(4);
    door->close();
    door->lock(7);
    door->lock(8);
    door->twice();
    printf("%d %d %d\n", door->below(3), door->below(-9), door->half());
    printf("%d %d\n", door->steps(0), door->steps(-1));
    printf("%d %d %d\n", door->inside(in), door->inside(out), door->knock(0));
    delete door;
    return 0;
}
