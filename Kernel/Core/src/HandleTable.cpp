// HandleTable: inserting, finding and removing handles.
#include "HandleTable.hpp"

namespace Core {

CbHandle HandleTable::Insert(Object* object) {
    std::uint32_t slot = 0;
    if (!freeSlots_.empty()) {
        slot = freeSlots_.back();
        freeSlots_.pop_back();
    } else if (entries_.size() < SlotLimit) {
        slot = static_cast<std::uint32_t>(entries_.size());
        entries_.push_back({});
    } else {
        return CB_INVALID_HANDLE;
    }
    Entry& entry = entries_[slot];
    entry.object = object;
    return static_cast<CbHandle>((entry.generation << SlotBits) | (slot + 1));
}

long long HandleTable::SlotOf(CbHandle handle) const {
    std::uint32_t slotPlusOne = handle & SlotLimit;
    std::uint32_t generation = handle >> SlotBits;
    if (slotPlusOne == 0 || slotPlusOne > entries_.size()) {
        return -1;
    }
    const Entry& entry = entries_[slotPlusOne - 1];
    return entry.object != nullptr && entry.generation == generation ? static_cast<long long>(slotPlusOne - 1) : -1;
}

Object* HandleTable::Lookup(CbHandle handle) const {
    long long slot = SlotOf(handle);
    return slot < 0 ? nullptr : entries_[static_cast<std::size_t>(slot)].object;
}

Object* HandleTable::Remove(CbHandle handle) {
    long long slot = SlotOf(handle);
    if (slot < 0) {
        return nullptr;
    }
    Entry& entry = entries_[static_cast<std::size_t>(slot)];
    Object* object = entry.object;
    entry.object = nullptr;
    entry.generation = entry.generation == GenerationLimit ? 1 : entry.generation + 1;
    freeSlots_.push_back(static_cast<std::uint32_t>(slot));
    return object;
}

void HandleTable::Clear() {
    entries_.clear();
    freeSlots_.clear();
}

}  // namespace Core
