// The memory of a program for DOS, and that of a raw image: one segment behind the other from 0 on, with no loader that knows segments.
#include "build/link/program.hpp"

#include <algorithm>
#include <format>

#include "build/link/fault.hpp"
#include "build/link/output.hpp"

namespace cb::build::linking {
namespace {

constexpr std::uint32_t kParagraph = 16;

}  // namespace

std::uint32_t Program::linear(const Location& at) const { return loaded_[at.loaded].address + at.offset; }

// A segment register holds the paragraph where the segment, or the first one of those that go together, begins.
std::uint16_t Program::paragraph(std::size_t loaded) const { return plan_.format == Format::RawBinary ? std::uint16_t{0} : static_cast<std::uint16_t>(loaded_[loaded].address / kParagraph); }

std::uint16_t Program::paragraph(std::size_t module, std::size_t segment) const {
    const auto& placed = placed_[module][segment];
    if (!placed || plan_.format == Format::RawBinary) return 0;
    const CombinedSegment& s = segments_[placed->segment];
    return s.group.empty() ? paragraph(s.loaded) : static_cast<std::uint16_t>(linear({s.loaded, s.offset}) / kParagraph);
}

std::optional<Program::Stack> Program::stack() const {
    const auto s = std::ranges::find(segments_, "STACK", &CombinedSegment::class_name);
    if (s == segments_.end()) return std::nullopt;
    const std::uint32_t begin = linear({s->loaded, s->offset});
    return Stack{static_cast<std::uint16_t>(begin / kParagraph), static_cast<std::uint16_t>(begin % kParagraph + s->size)};
}

void Program::load_for_dos() {
    constexpr std::uint32_t kMost = 0x10000, kUsualLimit = 0xFFFF;
    const bool is_raw = plan_.format == Format::RawBinary;
    std::uint32_t next = first_address_ = is_raw ? plan_.base.value_or(0) : 0;
    std::uint32_t together = 0;             // the size of what may go together without a group, as wlink counts it
    const CombinedSegment* first = nullptr; // of the loaded segment
    for (std::size_t i = 0; i < segments_.size(); ++i) {
        CombinedSegment& s = segments_[i];
        // (LINK packs data only when it was told to)
        const std::uint32_t limit = (s.is_code ? plan_.packed_code : plan_.packed_data).value_or(plan_.is_like_link && !s.is_code ? 0 : kUsualLimit);
        bool goes_along = first != nullptr && first->group == s.group;
        if (goes_along && s.group.empty()) {
            const std::uint32_t with = up_to(together, s.alignment) + s.size;
            goes_along = with < limit && first->is_code == s.is_code && first->is_32 == s.is_32 && (s.is_code || first->alignment == s.alignment);
            together = goes_along ? with : up_to(together, s.alignment) % kParagraph + s.size;
        } else {
            together = s.size;
        }
        next = up_to(next, s.alignment);
        if (!goes_along) {
            loaded_.push_back({.combined = {}, .address = next, .is_code = s.is_code, .is_32 = s.is_32});
            first = &s;
        }
        LoadedSegment& l = loaded_.back();
        s.loaded = loaded_.size() - 1;
        s.offset = next - l.address;
        l.size = s.offset + s.size;
        if (s.stored != 0) l.stored = s.offset + s.stored;
        l.is_code &= s.is_code;             // (a group of both is data)
        l.combined.push_back(i);
        next += s.size;
        if (!is_raw && !s.group.empty() && !s.is_32 && l.size > kMost && l.size - s.size <= kMost) say_(fault::kGroupTooLarge, std::format("the group {} is {} bytes larger than 64 KB", s.group, l.size - kMost));
    }
}

}  // namespace cb::build::linking
