// Numbers of 8 bytes in 16-bit code, as two halves of 4 bytes. Microsoft C 8 has none of them; C that was made from machine code has, for what `mul`
// gives and `div` takes. They are multiplied, divided and shifted by a variable with
// 32-bit instructions where the processor has them, else a word or a bit at a time (wide_numbers_8086.cpp).
#pragma once

#include <cstdint>
#include <functional>
#include <initializer_list>
#include <memory>
#include <vector>

#include "build/codegen16/build_tree.hpp"

namespace cb::build::codegen16 {

// Both give the same each time they are asked and change nothing, so that they may be cloned.
struct Wide {
    Node* low = nullptr;        // both U32
    Node* high = nullptr;
};

// `first` gets the steps that have to be done before the halves are asked for.
class WideNumbers {
public:
    // `number`: a floating number of 10 bytes.
    WideNumbers(Function& f, TreeBuilder& trees, bool is_386, std::function<Node*(double)> number) : f_(f), trees_(trees), is_386_(is_386), number_(std::move(number)) {}

    Wide constant(std::uint64_t value) const;
    // A number of 4 bytes and less made wide, with its sign or without.
    Wide widened(Node* value, bool with_sign, Node*& first);
    // Its halves in new variables, where they stay whatever is done to what they were made of.
    Wide kept(const Wide& w, Node*& first);
    Wide clone(const Wide& w) { return {trees_.clone(w.low), trees_.clone(w.high)}; }

    Wide bits(Op op, const Wide& a, const Wide& b);         // And, Or, Xor
    Wide complement(const Wide& a);
    Wide negate(const Wide& a, Node*& first);
    Wide add(const Wide& a, const Wide& b, Node*& first);
    Wide subtract(const Wide& a, const Wide& b, Node*& first);
    Wide multiply(const Wide& a, const Wide& b, Node*& first);
    Wide divide(const Wide& a, const Wide& b, bool with_sign, bool remainder, Node*& first);
    Wide shift(Op op, const Wide& a, bool with_sign, int by);
    Wide shift(Op op, const Wide& a, bool with_sign, Node* by, Node*& first);

    // 0 or 1.
    Node* compare(Relation relation, const Wide& a, const Wide& b, bool with_sign);
    Node* is_set(const Wide& a);

    Wide from_float(Node* value, Node*& first);
    Node* to_float(const Wide& a, bool with_sign, Type type, Node*& first);

    // One of the two, each with the steps that belong to it.
    struct Way {
        Wide value;
        Node* first = nullptr;
    };
    Wide choose(Node* test, const Way& then, const Way& otherwise, Node*& first);

private:
    // A piece of code that works on variables of the frame.
    struct Operand {
        std::initializer_list<std::uint8_t> bytes;
        int local = -1;         // ... and then how far this variable is from BP
        int plus = 0;
    };
    Node* piece(std::initializer_list<Operand> all);
    int in_frame(const Wide& w, Node*& first);
    Node* half(int local, int plus);
    Wide halves(int local) { return {half(local, 0), half(local, 4)}; }
    Node* put(int local, int plus, Node* value);
    Node* number(std::uint32_t value) const { return f_.constant(Type::U32, static_cast<std::int32_t>(value)); }
    Wide turned(const Wide& a, Node* sign, Node*& first);
    Node* sign_of(const Wide& a);
    Wide multiply_words(const Wide& a, const Wide& b, Node*& first);
    Wide divide_bits(const Wide& a, const Wide& b, bool remainder, Node*& first);
    void shift_bits(Op op, int x, int n, bool with_sign, Node*& first);

    Function& f_;
    TreeBuilder& trees_;
    bool is_386_;
    std::function<Node*(double)> number_;
};

}  // namespace cb::build::codegen16
