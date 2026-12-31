#include "build/link/fixed_names.hpp"

#include "build/link/output.hpp"

namespace cb::build::linking {

void put_fixed_name(Bytes& bytes, std::size_t at, const Fixup& f, const FixedName& name, bool is_like_link, bool is_code) {
    using Place = Fixup::Place;
    constexpr std::uint8_t kFarCall = 0x9A, kBreakpoint = 0xCC;
    const bool is_far = f.place == Place::Far16 || f.place == Place::Far32;
    if (is_like_link && (is_far || f.place == Place::Selector)) {
        if (is_far && is_code && f.offset != 0 && bytes[at - 1] == kFarCall) bytes[at - 1] = kBreakpoint;
        return;
    }
    const int size = f.place == Place::LowByte || f.place == Place::HighByte ? 1 : f.place == Place::Offset32 || f.place == Place::Far32 ? 4 : 2;
    if (f.place != Place::Selector) put_at(bytes, at, number_at(bytes, at, size) + (f.place == Place::HighByte ? name.offset >> 8 : name.offset), size);
    if (is_far || f.place == Place::Selector) put_at(bytes, is_far ? at + static_cast<std::size_t>(size) : at, name.paragraph, 2);
}

}  // namespace cb::build::linking
