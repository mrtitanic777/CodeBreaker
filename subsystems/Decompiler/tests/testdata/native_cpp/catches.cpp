// catches.cpp -- a C++ program with known source for CodeBreaker's try/catch recovery: virtual classes, exceptions thrown by value (a structure
// of one word, one of two, an int) and caught by reference and by value, state shared with the code that caught it (the count). No
// std::string, no objects whose destructors run while an exception goes by. Output is deterministic.
// Built (see build.cmd): cl /nologo /GR /EHsc /MD /O2 (or /Od) catches.cpp
#include <cstdio>

int g_caught = 0;   // (a global: what a catch changes of the function that caught is not seen by the decompiler)

struct Fault {
    int code;
};
struct Warning {
    int code;
    const char* text;
};

class Account {
public:
    __declspec(noinline) explicit Account(int balance) : balance_(balance), ops_(0) {}
    virtual ~Account() { std::printf("close %d\n", balance_); }
    virtual void deposit(int amount) {
        if (amount <= 0) throw Fault{1};
        balance_ += amount;
        ++ops_;
    }
    virtual void withdraw(int amount) {
        if (amount > balance_) throw Warning{2, "overdrawn"};
        balance_ -= amount;
        ++ops_;
    }
    int balance() const { return balance_; }
    int ops() const { return ops_; }

protected:
    int balance_;
    int ops_;
};

class Savings : public Account {
public:
    __declspec(noinline) explicit Savings(int balance) : Account(balance) {}
    void withdraw(int amount) override {
        if (amount > 50) throw 7;
        Account::withdraw(amount);
    }
};

__declspec(noinline) int step(Account* a, int n) {
    switch (n) {
    case 0: a->deposit(50); return 0;
    case 1: a->withdraw(20); return 1;
    case 2: a->deposit(0); return 2;
    case 3: a->withdraw(1000); return 3;
    default: a->withdraw(60); return 4;
    }
}

int main(int argc, char**) {
    Account* acct = new Savings(99 + argc);
    for (int n = 0; n < 5; ++n) {
        try {
            int r = step(acct, n);
            std::printf("step %d ok %d balance %d\n", n, r, acct->balance());
        } catch (const Warning& w) {
            ++g_caught;
            std::printf("warning %d %s\n", w.code, w.text);
        } catch (const Fault& f) {
            ++g_caught;
            std::printf("fault %d\n", f.code);
        } catch (int v) {
            ++g_caught;
            std::printf("int %d\n", v);
        }
    }
    std::printf("%d ops %d caught\n", acct->ops(), g_caught);
    delete acct;
    return 0;
}
