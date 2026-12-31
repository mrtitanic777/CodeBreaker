// Calls through a table of an object whose class the call does not show: classes whose functions at one place of the table take different numbers of
// parameters, a call that is another call's argument, and a function that calls one of its own object's.
extern "C" int printf(const char *, ...);
extern "C" int atoi(const char *);

class Lamp {   // most classes: the first function takes nothing
public:
    int level;
    Lamp(int l) : level(l) {}
    virtual int state();
    virtual void set(int a);
};
int Lamp::state() { printf("lamp %d\n", level); return level; }
void Lamp::set(int a) { level = a; printf("lamp set %d\n", a); }
class Red : public Lamp { public: Red(int l) : Lamp(l) {} virtual int state(); };
int Red::state() { printf("red %d\n", level); return level + 1; }
class Blue : public Lamp { public: Blue(int l) : Lamp(l) {} virtual int state(); };
int Blue::state() { printf("blue %d\n", level); return level + 2; }

class Scale {   // the first function takes two
public:
    int unit;
    Scale(int u) : unit(u) {}
    virtual int weigh(int a, int b);
    virtual int twice(int a);
    int both(int a);
};
int Scale::weigh(int a, int b) { printf("weigh %d %d by %d\n", a, b, unit); return a * unit + b; }
int Scale::twice(int a) { return weigh(a, a + 1) + weigh(a + 2, 7); }
int Scale::both(int a) { return twice(a) - weigh(3, a); }

int add(int a, int b, int c) { printf("add %d %d %d\n", a, b, c); return a + b + c; }

int use(Scale *s, Lamp *l, int n)
{
    int r = s->weigh(n, 5);
    r = add(l->state(), r, n);
    l->set(r);
    return r + s->weigh(r, 2);
}

Lamp *lamps[3];
Scale *scale;

int main()
{
    int i, sum = 0;
    lamps[0] = new Lamp(atoi("4"));
    lamps[1] = new Red(atoi("5"));
    lamps[2] = new Blue(atoi("6"));
    scale = new Scale(atoi("3"));
    for (i = 0; i < 3; i++) sum += use(scale, lamps[i], i + 1);
    printf("%d %d\n", sum, scale->both(sum));
    return 0;
}
