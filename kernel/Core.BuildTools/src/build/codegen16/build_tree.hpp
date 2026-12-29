// Trees for what the generator has no operator of its own for, made of those it has: values that are used more than once, bit fields, huge pointers.
// Whoever gives a function to the generator builds it with these.
#pragma once

#include "build/codegen16/tree.hpp"

#include <optional>

namespace cb::build::codegen16 {

// A member of a record that takes some of the bits of a number.
struct BitField {
    Type unit = Type::U16;    // the number they are in
    int start = 0;            // the lowest bit
    int width = 16;
    bool with_sign = false;   // the highest of them is a sign
};

class TreeBuilder {
public:
    explicit TreeBuilder(Function& f) : f_(f) {}

    Node* make(Op op, Type type, Node* a = nullptr, Node* b = nullptr);
    Node* clone(const Node* e);
    Node* load(Node* address, Type type, bool is_volatile = false);
    Node* store(Node* address, Type type, Node* value, bool is_volatile = false);
    // `value` as another type of the same size or another one; a near address becomes no far one here.
    Node* as(Node* value, Type type);

    // The address of a new variable of the frame.
    Node* variable(Type type);
    Node* record_variable(int size);
    // What is done first, then the value; `first` may be null.
    Node* after(Node* first, Node* value);
    // The value in a new variable, where it stays; `first` gets the step that puts it there.
    Node* kept(Node* value, Node*& first);
    // Something that gives the same each time and changes nothing: the address itself, or one that is kept.
    Node* steady(Node* value, Node*& first);
    // `a, b` as an address is b; `first` gets a.
    Node* without_comma(Node* address, Node*& first);

    // A bit field of the number at the address: its value, as an int or as wide as its number; and a value put there, which gives the field's new value.
    Node* field(Node* address, const BitField& at, bool is_volatile);
    Node* put_field(Node* address, const BitField& at, Node* value, bool is_volatile);

    // A far pointer moved by a number of 4 bytes, its segment too where the offset runs over: by one more shifted left by `shift`, which is
    // the address of the name that has that number for its value.
    Node* moved_huge(Node* pointer, Node* by, SymbolId shift);
    // The number of bytes when it is one that Microsoft C 8 has the carry tell for, not the shift: a number that fits an int, in optimized code.
    std::optional<std::int32_t> small_step(const Node& by) const;
    // Moved by such a number: the segment by `increment`, the address of the name that has a step of 64 KB for its value.
    Node* stepped_huge(Node* pointer, std::int32_t by, SymbolId increment);
    // The huge pointer at the address moved so; what is given is its new value, or the old one.
    Node* step_huge_at(Node* address, Type type, std::int32_t by, SymbolId increment, bool old_value);
    Node* segment_of(Node* pointer);
    Node* offset_of(Node* pointer);

private:
    Function& f_;
};

// It gives the same after memory has been written, and asking again does nothing: made of numbers, addresses and variables.
bool gives_the_same_again(const Node& e);

}  // namespace cb::build::codegen16
