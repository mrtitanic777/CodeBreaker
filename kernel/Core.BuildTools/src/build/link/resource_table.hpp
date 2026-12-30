// The resources of a program for 16-bit Windows: their table in the header and their bytes.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "core/bytes.hpp"

namespace cb::build::linking {

class ResourceTable {
public:
    ResourceTable() = default;
    // `file`: a .res file for 16 bits.
    explicit ResourceTable(ByteView file);

    std::size_t count() const { return all_.size(); }
    std::size_t size() const;                               // of the table
    // `first_at`: the resources stand there in the file, each at a multiple of `unit`, a power of two. Nothing: a place is too far for that.
    std::optional<Bytes> table(std::size_t first_at, std::uint32_t unit) const;
    Bytes data(std::uint32_t unit) const;

private:
    struct Resource {
        std::uint16_t kind = 0, name = 0, memory = 0;       // a number with the high bit, or the place of its text
        Bytes data;
    };
    std::vector<Resource> all_;                             // those of one kind together
    Bytes names_;
    std::size_t kinds_ = 0;
};

}  // namespace cb::build::linking
