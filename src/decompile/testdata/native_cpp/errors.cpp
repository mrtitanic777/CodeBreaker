// errors.cpp -- a C++ program with known source: exceptions (throw, catch by type and by base, rethrow), std::string and
// std::vector members, a class with a copy constructor and RAII. Output is deterministic.
// Built (see build.cmd): cl /nologo /GR /EHsc /MD /O2 (or /Od) errors.cpp
#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>

class Ledger {
public:
    __declspec(noinline) explicit Ledger(std::string owner) : owner_(std::move(owner)) {}
    __declspec(noinline) void add(const std::string& what, int cents) {
        if (cents == 0) throw std::invalid_argument("zero amount for " + what);
        if (balance_ + cents < 0) throw std::runtime_error("overdrawn by " + std::to_string(-(balance_ + cents)));
        entries_.push_back(what);
        balance_ += cents;
    }
    int balance() const { return balance_; }
    size_t size() const { return entries_.size(); }
    const std::string& owner() const { return owner_; }
    std::string last() const { return entries_.empty() ? std::string("none") : entries_.back(); }
private:
    std::string owner_;
    std::vector<std::string> entries_;
    int balance_ = 0;
};

class Guard {
public:
    explicit Guard(const char* what) : what_(what) { std::printf("enter %s\n", what_); }
    ~Guard() { std::printf("leave %s\n", what_); }
private:
    const char* what_;
};

struct Fault { int code; };

__declspec(noinline) int run(Ledger& l, int step) {
    Guard g("run");
    switch (step) {
    case 0: l.add("salary", 5000); return 0;
    case 1: l.add("rent", -1200); return 1;
    case 2: l.add("nothing", 0); return 2;
    case 3: l.add("yacht", -90000); return 3;
    default: throw Fault{step};
    }
}

int main() {
    Ledger l("ann");
    int caught = 0;
    for (int step = 0; step < 5; ++step) {
        try {
            int r = run(l, step);
            std::printf("step %d ok %d balance %d last %s\n", step, r, l.balance(), l.last().c_str());
        } catch (const std::invalid_argument& e) {
            ++caught;
            std::printf("invalid: %s\n", e.what());
        } catch (const std::exception& e) {
            ++caught;
            std::printf("error: %s\n", e.what());
        } catch (const Fault& f) {
            ++caught;
            std::printf("fault %d\n", f.code);
        }
    }
    std::printf("%s %zu entries %d caught\n", l.owner().c_str(), l.size(), caught);
    return 0;
}
