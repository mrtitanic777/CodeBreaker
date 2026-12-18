// zoo.cpp -- a C++ program with known source for CodeBreaker's native C++ route: single and multiple inheritance, virtual and pure
// virtual functions, constructors and destructors that print, data members of several widths, a static member. Output is
// deterministic. Built (see build.cmd): cl /nologo /GR /EHsc /MD /O2 (or /Od) zoo.cpp
#include <cstdio>

class Animal {
public:
    __declspec(noinline) explicit Animal(int legs) : legs_(legs) { ++count_; std::printf("Animal(%d)\n", legs); }
    virtual ~Animal() { --count_; std::printf("~Animal\n"); }
    virtual const char* name() const = 0;
    virtual int speed() const { return legs_ * 10; }
    int legs() const { return legs_; }
    static int count() { return count_; }
protected:
    int legs_;
    static int count_;
};
int Animal::count_ = 0;

class Dog : public Animal {
public:
    __declspec(noinline) Dog() : Animal(4), tricks_(0) { std::printf("Dog\n"); }
    ~Dog() override { std::printf("~Dog %d\n", tricks_); }
    const char* name() const override { return "dog"; }
    virtual void learn() { ++tricks_; }
    int tricks() const { return tricks_; }
private:
    int tricks_;
};

class Bird : public Animal {
public:
    __declspec(noinline) Bird() : Animal(2), wingspan_(1.5) { std::printf("Bird\n"); }
    ~Bird() override { std::printf("~Bird\n"); }
    const char* name() const override { return "bird"; }
    int speed() const override { return static_cast<int>(wingspan_ * 40.0); }
    void grow(double by) { wingspan_ += by; }
private:
    double wingspan_;
};

class Swimmer {
public:
    __declspec(noinline) Swimmer() { std::printf("Swimmer\n"); }
    virtual int depth() const { return depth_; }
    virtual void dive(int by) { depth_ += by; }
    virtual ~Swimmer() { std::printf("~Swimmer\n"); }
protected:
    int depth_ = 3;
};

class Duck : public Bird, public Swimmer {
public:
    __declspec(noinline) Duck() { std::printf("Duck\n"); }
    ~Duck() override { std::printf("~Duck\n"); }
    const char* name() const override { return "duck"; }
    void dive(int by) override { depth_ += 2 * by; }
};

__declspec(noinline) Animal* make(int kind) {
    switch (kind % 3) {
    case 0: return new Dog();
    case 1: return new Bird();
    default: return new Duck();
    }
}

int main(int argc, char**) {
    Animal* zoo[3];
    for (int i = 0; i < 3; ++i) zoo[i] = make(i + argc - 1);
    int total = 0;
    for (Animal* a : zoo) {
        std::printf("%s legs=%d speed=%d\n", a->name(), a->legs(), a->speed());
        total += a->speed();
    }
    if (Dog* d = dynamic_cast<Dog*>(zoo[0])) { d->learn(); d->learn(); std::printf("tricks %d\n", d->tricks()); }
    if (Swimmer* s = dynamic_cast<Swimmer*>(zoo[2])) { s->dive(5); std::printf("depth %d\n", s->depth()); }
    std::printf("total %d alive %d\n", total, Animal::count());
    for (Animal* a : zoo) delete a;
    std::printf("alive %d\n", Animal::count());
    Swimmer* extra = new Swimmer();
    extra->dive(2);
    std::printf("extra %d\n", extra->depth());
    delete extra;
    return 0;
}
