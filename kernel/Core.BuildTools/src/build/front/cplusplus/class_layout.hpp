// Where everything in an object lies, and the tables it points to, as Visual C++ 1.52c, 2.0 and 4.0 have it.
//
//     lay_out(declaration, types);                       // once its members are declared: offsets, size, table
//     pointers for (const VirtualTable& t : virtual_tables(c, target))    // ??_7C@@6B...: what the constructor of a C
//     writes at t.offset
//
// An object begins with a pointer to its virtual functions, unless a base has one: that base then comes first and the
// class adds to its table. The bases follow as they are written, then a pointer to where the virtual bases are (again
// unless a base has one), the members, and the virtual bases at the end. Checked against the three compilers with
// classes made at random.
#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "build/front/declarations.hpp"
#include "build/front/types.hpp"

namespace cb::build::front::cplusplus {

// Fills in the class's layout, the offsets of its bases and members, which of its functions are virtual because they
// take the place of a base's, and their places in the table. Its bases have theirs already.
void lay_out(ClassDeclaration& c, const TypeTable& types);
// How a pointer to a member of `c` is made: by its bases, and once they have their places also by those.
Inheritance inheritance_of(const ClassDeclaration& c);

// A base class somewhere in an object of another class.
struct BasePart {
    const ClassDeclaration* type = nullptr;
    std::uint32_t offset = 0;
    const ClassDeclaration* in = nullptr; // the virtual base it is, or is in
    bool operator==(const BasePart& other) const { return type == other.type && offset == other.offset; }
};
// The object itself and all bases in it, each virtual one once.
std::vector<BasePart> parts_of(const ClassDeclaration& c);
// Where a virtual base is in an object of just this class.
std::uint32_t virtual_base_offset(const ClassDeclaration& c, const ClassDeclaration& base);

// The code a virtual function is entered by from one table.
struct VirtualEntry {
    FunctionDeclaration* function = nullptr;
    std::int32_t adjust = 0;                  // taken off `this` on the way
    std::optional<std::int32_t> displacement; // where, from `this`, the word is that is taken off before that
    bool is_direct() const { return adjust == 0 && !displacement; }
};
struct VirtualTable {
    std::vector<const ClassDeclaration*> name; // which of the class's tables it is (names.hpp: path)
    std::uint32_t offset = 0;                  // of the pointer to it in the object
    std::vector<VirtualEntry> entries;
    Distance distance = Distance::Default; // as that of the class that began it: the pointer is near or far as well
};
// The tables an object of this class has, in the order of their places.
std::vector<VirtualTable> virtual_tables(const ClassDeclaration& c, const Target& target);

struct VirtualBaseTable {
    std::vector<const ClassDeclaration*> name;
    std::uint32_t offset = 0;          // of the pointer to it in the object
    std::vector<std::int32_t> entries; // from that pointer: to the start of its class, then to each virtual base
    Distance distance = Distance::Default;
};
std::vector<VirtualBaseTable> virtual_base_tables(const ClassDeclaration& c);

// A place in an object: from its start, or from the start of a virtual base in it.
struct Place {
    const ClassDeclaration* in = nullptr;
    std::uint32_t offset = 0;
    bool operator==(const Place&) const = default;
};
// What `this` is when a member function is entered, in an object of its class. A virtual function that takes the place
// of a base's gets the address of that base.
Place this_place(const FunctionDeclaration& function);
std::uint32_t this_offset(const FunctionDeclaration& function); // (in an object of just its class)
Distance table_distance(const FunctionDeclaration& function);   // of the table a virtual one is called by

// The pointer to where the virtual bases are that a class uses for all of its own.
struct VirtualBasePointer {
    std::uint32_t offset = 0; // in the object
    std::uint32_t start = 0;  // of the class that has it as a member of its own: the table's first entry leads there
    Distance distance = Distance::Default;
};
std::optional<VirtualBasePointer> virtual_base_pointer(const ClassDeclaration& c);

// The base's function that a member function takes the place of, or a null pointer.
bool overrides(const FunctionDeclaration& function, const FunctionDeclaration& base);

} // namespace cb::build::front::cplusplus
