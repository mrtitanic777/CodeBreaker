// Objects a function keeps in its frame of a class without virtual functions, as MFC's CString is: the unwinding tables name its destructor, and nothing
// its constructors, three of which take one argument.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#pragma auto_inline(off)

int alive = 0;

class Text {
public:
    Text();
    Text(const char *from);
    Text(const Text &from);
    Text(int number);
    ~Text();
    void add(const char *more);
    int length();
    const char *read();
private:
    char *data_;
};

Text::Text() {
    data_ = (char *)malloc(64);
    data_[0] = 0;
    ++alive;
}

Text::Text(const char *from) {
    data_ = (char *)malloc(64);
    strcpy(data_, from);
    ++alive;
}

Text::Text(const Text &from) {
    data_ = (char *)malloc(64);
    strcpy(data_, from.data_);
    ++alive;
}

Text::Text(int number) {
    data_ = (char *)malloc(64);
    sprintf(data_, "%d", number);
    ++alive;
}

Text::~Text() {
    free(data_);
    --alive;
}

void Text::add(const char *more) { strcat(data_, more); }
int Text::length() { return (int)strlen(data_); }
const char *Text::read() { return data_; }

class Shelf {
public:
    Shelf(int room);
    virtual ~Shelf();
    virtual int put(Text &what, int times);
private:
    int room_;
};

Shelf::Shelf(int room) : room_(room) {}
Shelf::~Shelf() { printf("shelf of %d gone\n", room_); }

int Shelf::put(Text &what, int times) {
    if (times > room_) throw times;
    for (int i = 0; i < times; i++) what.add("+");
    printf("put %s\n", what.read());
    return what.length();
}

int empty_one(Shelf *shelf, int times) {
    Text t;
    t.add("none");
    if (shelf->put(t, times) > 6) printf("long\n");
    return 0;
}

int named(Shelf *shelf, const char *name, int times) {
    Text t(name);
    int length = shelf->put(t, times);
    if (length == 5) return length;
    t.add("!");
    printf("%s\n", t.read());
    return length + 1;
}

int copied(Shelf *shelf, Text &from, int times) {
    Text t(from);
    t.add("*");
    return shelf->put(t, times) + alive;
}

int numbered(Shelf *shelf, int number) {
    int sum = 0;
    for (int i = 0; i < 3; i++) {
        Text t(number + i);
        sum += shelf->put(t, i);
    }
    return sum;
}

int main() {
    Shelf shelf(4);
    Text first("first");
    printf("%d\n", empty_one(&shelf, 3));
    printf("%d\n", named(&shelf, "ab", 3));
    printf("%d\n", named(&shelf, "abcd", 2));
    printf("%d\n", copied(&shelf, first, 1));
    printf("%d\n", numbered(&shelf, 98));
    try {
        named(&shelf, "thrown", 9);
    } catch (int e) {
        printf("caught %d, alive %d\n", e, alive);
    }
    printf("alive %d\n", alive);
    return 0;
}
