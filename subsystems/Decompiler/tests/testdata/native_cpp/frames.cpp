// Classes whose constructors and destructors have exception handling frames, as the compilers of the 1990s made them: a base that has to be
// destroyed when what follows it throws, a class that adds nothing, one built from numbers, and a pointer thrown and caught.
// Built by Visual C++ 4.0: cl /nologo /O2 /GX /GR /MD /Feframes_vc4_O2.exe frames.cpp
#include <stdio.h>

int alive = 0;

class Shape {
public:
    Shape();
    virtual ~Shape();
    virtual int area() const;
    int id;
};

class Square : public Shape {
public:
    Square(int side);
    virtual ~Square();
    virtual int area() const;
    int side;
};

class Tile : public Square {
public:
    Tile(int side, int colour);
    virtual ~Tile();
    virtual int area() const;
    int colour;
};

class Trouble {
public:
    Trouble(int code) : code(code) {}
    virtual ~Trouble() {}
    virtual int what() const { return code; }
    int code;
};

Shape::Shape() { id = ++alive; printf("shape %d\n", id); }
Shape::~Shape() { printf("shape %d gone\n", id); --alive; }
int Shape::area() const { return 0; }

static void check(int n) {
    if (n < 0) throw new Trouble(n);
}

Square::Square(int s) { check(s); side = s; printf("square %d\n", side); }
Square::~Square() { printf("square %d gone\n", side); }
int Square::area() const { return side * side; }

Tile::Tile(int s, int c) : Square(s) { check(c); colour = c; }
Tile::~Tile() {}
int Tile::area() const { return Square::area() + colour; }

int failures = 0;

static void try_one(int side, int colour) {
    try {
        Shape *tile = new Tile(side, colour);
        printf("area %d\n", tile->area());
        delete tile;
    } catch (Trouble *t) {
        failures += t->what();
        delete t;
    }
}

int main() {
    try_one(3, 1);
    try_one(-5, 1);
    try_one(4, -7);
    printf("failures %d, alive %d\n", failures, alive);
    return 0;
}
