#include "build/front/layout.hpp"

#include <algorithm>

namespace cb::build::front {

std::uint32_t FieldPlacer::aligned(std::uint32_t offset, std::uint32_t alignment) const {
    return (offset + alignment - 1) / alignment * alignment;
}

void FieldPlacer::start_at(Layout before) {
    size_ = before.size;
    alignment_ = before.alignment;
    unit_size_ = unit_bits_ = 0;
}

std::uint32_t FieldPlacer::place(Layout thing) {
    unit_size_ = unit_bits_ = 0;
    const std::uint32_t alignment = std::min(thing.alignment, packing_);
    alignment_ = std::max(alignment_, alignment);
    const std::uint32_t at = is_union_ ? 0 : aligned(size_, alignment);
    size_ = std::max(size_, at + thing.size);
    return at;
}

// A bit field goes into the number the one before it is in, when its own has the same size and there is room. A width of
// 0 closes that number and aligns what follows as its own type is; behind something that is no bit field it does nothing.
void FieldPlacer::place(FieldDeclaration& field) {
    const Layout number = types_.layout_of(field.type);
    if (!field.is_bit_field) {
        field.offset = place(number);
        return;
    }
    if (field.bit_width == 0) {
        if (unit_size_ != 0) place(Layout{0, number.alignment});
        return;
    }
    const bool fits = number.size == unit_size_ && unit_bits_ + field.bit_width <= 8 * number.size;
    if (!fits || is_union_) {
        unit_offset_ = place(number);
        unit_size_ = number.size;
    }
    field.offset = unit_offset_;
    field.bit_offset = static_cast<std::uint8_t>(unit_bits_);
    unit_bits_ += field.bit_width;
}

Layout FieldPlacer::finished() const { return {aligned(size_, alignment_), alignment_}; }

}  // namespace cb::build::front
