#include "build/front/layout.hpp"

#include <algorithm>

namespace cb::build::front {

std::uint32_t FieldPlacer::aligned(std::uint32_t offset, std::uint32_t alignment) const {
    const std::uint32_t a = std::max(1u, std::min(alignment, packing_));
    return (offset + a - 1) / a * a;
}

void FieldPlacer::start_at(Layout before) {
    size_ = before.size;
    alignment_ = std::max(alignment_, before.alignment);
    unit_size_ = 0;
}

std::uint32_t FieldPlacer::place(Layout thing) {
    const std::uint32_t offset = is_union_ ? 0 : aligned(size_, thing.alignment);
    size_ = std::max(size_, offset + thing.size);
    alignment_ = std::max(alignment_, std::min(thing.alignment, packing_));
    unit_size_ = 0;
    return offset;
}

void FieldPlacer::place(FieldDeclaration& field) {
    const Layout type = types_.layout_of(field.type);
    if (!field.is_bit_field) {
        field.offset = place(type);
        return;
    }
    if (field.bit_width == 0) {         // the next one begins a number of its own
        unit_size_ = 0;
        field.offset = size_;
        return;
    }
    if (is_union_ || unit_size_ != type.size || unit_bits_ + field.bit_width > type.size * 8) {
        unit_offset_ = place(type);
        unit_size_ = type.size;
        unit_bits_ = 0;
    }
    field.offset = unit_offset_;
    field.bit_offset = static_cast<std::uint8_t>(unit_bits_);
    unit_bits_ += field.bit_width;
}

Layout FieldPlacer::finished() const { return {aligned(size_, alignment_), alignment_}; }

}  // namespace cb::build::front
