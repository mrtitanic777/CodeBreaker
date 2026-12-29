// Where the fields of a record are.
#pragma once

#include <cstdint>

#include "build/front/declarations.hpp"
#include "build/front/types.hpp"

namespace cb::build::front {

// Takes one field after another. A class with bases and virtual functions starts it behind them.
class FieldPlacer {
public:
    FieldPlacer(const TypeTable& types, bool is_union, int packing) : types_(types), is_union_(is_union), packing_(static_cast<std::uint32_t>(packing)) {}

    void start_at(Layout before);                   // size and alignment of what is there already
    std::uint32_t place(Layout thing);              // something that is no field; where it is
    void place(FieldDeclaration& field);            // fills offset and bit_offset
    Layout so_far() const { return {size_, alignment_}; }
    std::uint32_t bits_size() const { return unit_size_; }     // of the number the last field has its bits in; 0: it is no bit field
    Layout finished() const;                        // the size made a multiple of the alignment

private:
    std::uint32_t aligned(std::uint32_t offset, std::uint32_t alignment) const;

    const TypeTable& types_;
    bool is_union_;
    std::uint32_t packing_;
    std::uint32_t size_ = 0, alignment_ = 1;
    // The number the last bit fields are in.
    std::uint32_t unit_offset_ = 0, unit_size_ = 0, unit_bits_ = 0;
};

}  // namespace cb::build::front
