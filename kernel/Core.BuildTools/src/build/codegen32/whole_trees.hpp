// What the passes over the trees of whole.hpp ask of them, before code is made: which variables are simple, which values are known, what an address is.
#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <vector>

#include "build/codegen32/whole.hpp"

namespace cb::build::codegen32::whole {

template <class F>
void each_below(const Node& n, F&& f) {
    for (const Node* x : {n.a, n.b, n.c})
        if (x != nullptr) f(*x);
    for (const Node* x : n.arguments) f(*x);
}

constexpr bool is_small(Type t) { return t >= Type::I8 && t <= Type::U32; }
constexpr bool is_word(Type t) { return t == Type::I32 || t == Type::U32; }
// `v` as a value of the type.
std::int64_t as(Type t, std::int64_t v);

// The locals whose address is used for nothing but to read and write them whole.
class Simple {
public:
    explicit Simple(const Function& f);
    // The one that a Load, an Assign or an Update is of, or -1.
    int of(const Node& n) const;

private:
    bool names(const Node& n) const;
    void look(const Node& n);

    const Function& f_;
    std::vector<bool> is_;
};

// The variables whose values are known, as numbers, at a place of the function.
class Known {
public:
    // Before step `at`: from what the statements in front of it say that come one after the other.
    Known(const Function& f, const Simple& simple, std::size_t at);
    std::optional<std::int64_t> value_of(int local) const;
    std::optional<std::int64_t> value_of(const Node& n) const;

private:
    void done(const Node& n);
    void forget(const Node& n);

    const Simple& simple_;
    std::map<int, std::int64_t> numbers_;
};

// An address as a sum: of a name or a local's place, a number, and variables times numbers.
struct Sum {
    const Node* name = nullptr;
    std::uint32_t number = 0;
    std::map<int, std::uint32_t> variables;      // each with how many times

    bool has_name_of(const Sum& o) const;
    bool goes_with(const Sum& o) const { return has_name_of(o) && variables == o.variables; }
    // Whether an instruction's operand can say it.
    bool is_operand() const;
};
// `v += number`, of a simple variable of 4 bytes: which one, and the number.
struct Change {
    int local;
    std::uint32_t by;
};
std::optional<Change> change_of(const Node& n, const Simple& simple);

Node* copy(Function& f, const Node* n);
Node* place_of(Function& f, int local);
Node* read(Function& f, int local);
Node* add_to(Function& f, int local, Node* by);
Node* tree_of(Function& f, const Sum& sum, const Known& known);
Step evaluate(Node* n);
// How many steps lead to the label.
int uses_of(const Function& f, int label);
// Whether the label is one of those that stand at `at`.
bool stands_at(const Function& f, std::size_t at, int label);

}  // namespace cb::build::codegen32::whole
