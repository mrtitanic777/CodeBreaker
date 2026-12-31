// The .res file: Microsoft's layout for 16 bits and the one for 32.
#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "build/rc/options.hpp"
#include "build/rc/reader.hpp"
#include "core/bytes.hpp"

namespace cb::build::rc {

// The numbers of the kinds.
enum class Kind : std::uint16_t {
    Cursor = 1, Bitmap = 2, Icon = 3, Menu = 4, Dialog = 5, String = 6, FontDirectory = 7, Font = 8, Accelerators = 9, RcData = 10, MessageTable = 11, GroupCursor = 12,
    GroupIcon = 14, NameTable = 15, Version = 16, DialogInclude = 17, PlugPlay = 19, Vxd = 20,
};

namespace memory {
inline constexpr std::uint16_t kMoveable = 0x10, kPure = 0x20, kPreload = 0x40, kDiscardable = 0x1000;
}

struct Heading {
    Name kind;
    Name name;
    std::uint16_t memory = memory::kMoveable | memory::kPure;
    // 32 bits
    std::uint16_t language = 0;
    std::uint32_t version = 0, characteristics = 0;
};

class ResourceFile {
public:
    explicit ResourceFile(const Options& options);

    void add(const Heading& heading, ByteView data);
    Bytes take() { return std::move(out_); }

private:
    Options options_;
    Bytes out_;
};

// One resource of a .res file.
struct Entry {
    Heading heading;
    ByteView data;
};

// What a .res file holds, without the empty resource that a file of 32 bits begins with; nothing when it is not such a file.
std::optional<std::vector<Entry>> entries_of(ByteView file, bool is_32);

// Whether it is a .res file in the layout of Open Watcom's own (what its wrc writes without -zm), which only its linker reads.
bool is_open_watcoms(ByteView file);

}  // namespace cb::build::rc
