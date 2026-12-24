// HandleTable: handles to objects. A handle is (generation << 20) | (slot + 1): a closed handle's slot is reused
// with the next generation, so an old handle never reaches the new object.
#pragma once

#include "CbCore.h"
#include "Object.hpp"

#include <cstdint>
#include <vector>

namespace Core {

class HandleTable {
public:
    // The new handle, or CB_INVALID_HANDLE when every slot is in use.
    CbHandle Insert(Object* object);
    Object* Lookup(CbHandle handle) const;
    // The object the handle pointed to, or null when the handle was not open.
    Object* Remove(CbHandle handle);
    void Clear();

private:
    static constexpr std::uint32_t SlotBits = 20;
    static constexpr std::uint32_t SlotLimit = (1u << SlotBits) - 1;
    static constexpr std::uint32_t GenerationLimit = (1u << (32 - SlotBits)) - 1;

    struct Entry {
        Object* object = nullptr;
        std::uint32_t generation = 1;
    };

    // The slot the handle names when it is open; -1 otherwise.
    long long SlotOf(CbHandle handle) const;

    std::vector<Entry> entries_;
    std::vector<std::uint32_t> freeSlots_;
};

}  // namespace Core
