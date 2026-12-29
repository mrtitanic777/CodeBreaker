#include "build/rc/resource_file.hpp"

#include "build/rc/data.hpp"

namespace cb::build::rc {

ResourceFile::ResourceFile(const Options& options) : options_(options) {
    if (options.is_32) add({std::uint16_t{0}, std::uint16_t{0}, 0}, {});        // (by this one a file of 32 bits is known)
}

void ResourceFile::add(const Heading& heading, ByteView data) {
    Data names(options_);
    names.name(heading.kind);
    names.name(heading.name);
    Data out(options_);
    const auto size = static_cast<std::uint32_t>(data.size());
    if (options_.is_32) {
        names.align();
        constexpr std::size_t kFixed = 24;          // of the header without the names
        out.u32(size);
        out.u32(static_cast<std::uint32_t>(names.size() + kFixed));
        out.bytes(names.take());
        out.u32(0);
        out.u16(heading.memory);
        out.u16(heading.language);
        out.u32(heading.version);
        out.u32(heading.characteristics);
        out.bytes(data);
        out.align();
    } else {
        out.bytes(names.take());
        out.u16(heading.memory);
        out.u32(size);
        out.bytes(data);
    }
    append(out_, out.take());
}

}  // namespace cb::build::rc
