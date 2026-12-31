#include "build/link/resource_table.hpp"

#include <algorithm>
#include <bit>
#include <cctype>
#include <map>
#include <string>
#include <variant>

#include "build/link/fault.hpp"
#include "build/link/output.hpp"
#include "build/rc/resource_file.hpp"

namespace cb::build::linking {
namespace {
constexpr std::uint16_t kIsNumber = 0x8000;
constexpr std::size_t kKindSize = 8, kEntrySize = 12;
}

ResourceTable::ResourceTable(ByteView file) {
    if (rc::is_open_watcoms(file)) throw Fault(fault::kBadObject, "the file of resources is of Open Watcom's own kind: make it with codebreaker rc, or with wrc's -zm");
    const auto entries = rc::entries_of(file, false);
    if (!entries) throw Fault(fault::kBadObject, "the file of resources is not one for 16-bit Windows");
    // The kinds first, to know how long the table is before the texts.
    std::vector<rc::Name> kinds;
    for (const rc::Entry& e : *entries)
        if (std::ranges::find(kinds, e.heading.kind) == kinds.end()) kinds.push_back(e.heading.kind);
    kinds_ = kinds.size();
    const std::size_t texts_at = 4 + kinds.size() * kKindSize + entries->size() * kEntrySize;
    std::map<std::string, std::uint16_t> known;
    const auto number = [&](const rc::Name& n) {
        if (const auto* const v = std::get_if<std::uint16_t>(&n)) return static_cast<std::uint16_t>(*v | kIsNumber);
        const std::string& text = std::get<std::string>(n);
        const auto [at, is_new] = known.try_emplace(text, static_cast<std::uint16_t>(texts_at + names_.size()));
        if (is_new) put_text(names_, text);
        return at->second;
    };
    for (const rc::Name& kind : kinds)
        for (const rc::Entry& e : *entries)
            if (e.heading.kind == kind) all_.push_back({number(kind), number(e.heading.name), e.heading.memory, Bytes(e.data.begin(), e.data.end())});
}

std::size_t ResourceTable::size() const { return all_.empty() ? 0 : 4 + kinds_ * kKindSize + all_.size() * kEntrySize + names_.size(); }

std::optional<Bytes> ResourceTable::table(std::size_t first_at, std::uint32_t unit) const {
    Bytes out;
    if (all_.empty()) return out;
    std::size_t at = first_at / unit;
    put(out, static_cast<std::uint32_t>(std::countr_zero(unit)), 2);
    for (std::size_t i = 0; i < all_.size();) {
        const std::size_t end = static_cast<std::size_t>(std::find_if(all_.begin() + static_cast<std::ptrdiff_t>(i), all_.end(), [&](const Resource& r) { return r.kind != all_[i].kind; }) - all_.begin());
        put(out, all_[i].kind, 2);
        put(out, static_cast<std::uint32_t>(end - i), 2);
        put(out, 0, 4);
        for (; i < end; ++i) {
            const std::size_t units = (all_[i].data.size() + unit - 1) / unit;
            if (at + units > 0xFFFF) return std::nullopt;
            put(out, static_cast<std::uint32_t>(at), 2);
            put(out, static_cast<std::uint32_t>(units), 2);
            put(out, all_[i].memory, 2);
            put(out, all_[i].name, 2);
            put(out, 0, 4);
            at += units;
        }
    }
    put(out, 0, 2);
    append(out, names_);
    return out;
}

Bytes ResourceTable::data(std::uint32_t unit) const {
    Bytes out;
    for (const Resource& r : all_) {
        append(out, r.data);
        fill_up_to(out, unit);
    }
    return out;
}

}  // namespace cb::build::linking
