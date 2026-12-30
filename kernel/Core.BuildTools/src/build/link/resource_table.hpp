// The resources of a program for 16-bit Windows: their table in the header and their bytes.
#pragma once

#include <cstddef>
#include <vector>

#include "core/bytes.hpp"

namespace cb::build::linking {

class ResourceTable {
public:
    ResourceTable() = default;
    // `file`: a .res file for 16 bits. `alignment`: of the resources' places, a power of two.
    ResourceTable(ByteView file, std::uint32_t alignment);

    std::size_t count() const { return all_.size(); }
    std::size_t size() const;                               // of the table
    Bytes table(std::size_t first_at) const;                // the resources stand there in the file
    Bytes data() const;

private:
    struct Resource {
        std::uint16_t kind = 0, name = 0, memory = 0;       // a number with the high bit, or the place of its text
        Bytes data;
    };
    std::uint32_t shift_ = 0;
    std::vector<Resource> all_;                             // those of one kind together
    Bytes names_;
    std::size_t kinds_ = 0;
};

}  // namespace cb::build::linking
