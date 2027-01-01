// What functions built without optimisation give back: a value kept in a variable first, one smaller than a register, what another such function gave, nothing.
#include <stdio.h>

int seen = 70000;

class Meter {
public:
    Meter(int start);
    virtual ~Meter();
    virtual int read(int scale);
    unsigned short low(int scale);
    unsigned char flag(int limit);
    int inside(Meter *low, Meter *high);
private:
    int value_;
};

Meter::Meter(int start) : value_(start) {}
Meter::~Meter() { printf("meter %d gone\n", value_); }

int Meter::read(int scale) {
    int result = value_ * scale;
    return result;
}

unsigned short Meter::low(int scale) {
    unsigned short result = 0;
    result = (unsigned short)read(scale);
    return result;
}

unsigned char Meter::flag(int limit) {
    if (value_ > limit) return 1;
    return 0;
}

unsigned short halved(Meter *meter, int scale) {
    unsigned short result = 7;
    result = (unsigned short)(meter->low(scale) / 2);
    return result;
}

unsigned short handed_on(Meter *meter) { return halved(meter, 3); }

int summed(Meter *meter) {
    int result = handed_on(meter) + meter->low(1);
    return result;
}

void noted(Meter *meter) {
    seen += meter->read(1);
    printf("seen %d\n", seen);
}

inline int stepped(int value) { return value * 3; }

int Meter::inside(Meter *low, Meter *high) {
    return read(1) > low->read(1) && read(2) < high->read(3);
}

int counted(Meter *meter) {
    int total = meter->read(1);
    int last = meter->read(total & 3);
    noted(meter);
    seen = stepped(seen);
    noted(meter);
    return last;
}

int main() {
    Meter meter(68123);
    printf("%d\n", meter.read(2));
    printf("%u\n", (unsigned int)meter.low(5));
    printf("%u\n", (unsigned int)handed_on(&meter));
    printf("%d\n", summed(&meter));
    if (meter.flag(68000)) printf("over\n");
    if (!meter.flag(69000)) printf("not over\n");
    if (handed_on(&meter) > 65535) printf("never\n");
    noted(&meter);
    Meter low(5), high(90000);
    printf("%d %d %d\n", meter.inside(&low, &high), low.inside(&meter, &high), high.inside(&low, &meter));
    printf("%d\n", counted(&meter));
    return 0;
}
