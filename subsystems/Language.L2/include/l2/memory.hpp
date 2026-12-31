// l2/memory.hpp -- what a function's L2 leaves open about the memory it reads and writes (docs/design/l2.md, "Reads and writes").
//
// The decompiler states on each node that stands for a machine's read or write what that read or write was (ir::Access). Where that is
// missing, or the types around the node say something else, a back end can only guess: this finds those places. It changes nothing.
#pragma once

#include <cstddef>
#include <string_view>
#include <vector>

#include "l2/ir.hpp"

namespace cb::translate::l2 {

enum class Open : unsigned char {
    NoAccess,       // memory is read or written through a pointer, and nothing says how
    NoSegment,      // the instruction's segment is not known
    OtherSegment,   // the pointer's type names another segment than the instruction uses
    OtherSize,      // the value's type is not as wide as what the instruction moves
};
std::string_view to_text(Open open);

struct OpenAccess {
    const ir::Node* node = nullptr;
    Open open = Open::NoAccess;
    bool write = false;
};

struct MemoryFacts {
    std::size_t reads = 0;    // those the decompiler stated
    std::size_t writes = 0;
    std::vector<OpenAccess> open;
};
// Every read and write under `root` (a function, or a module of them), in document order.
MemoryFacts memory_facts(const ir::Node* root);

// The bytes a value of this type takes, where the type says so; 0 where it does not.
std::size_t bytes_of(const ir::TypeP& type);

}  // namespace cb::translate::l2
