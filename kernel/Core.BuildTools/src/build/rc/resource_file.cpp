#include "build/rc/resource_file.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>

#include "build/rc/data.hpp"

namespace cb::build::rc {
namespace {

// Numbers and names from the start to the end of a file. Behind the end there is nothing but noughts, and it is `failed`.
class Cursor {
public:
    explicit Cursor(ByteView bytes) : bytes_(bytes) {}

    std::uint32_t u8() {
        if (at_ < bytes_.size()) return bytes_[at_++];
        has_failed_ = true;
        return 0;
    }
    std::uint32_t u16() {
        const std::uint32_t low = u8();
        return low | u8() << 8;
    }
    std::uint32_t u32() {
        const std::uint32_t low = u16();
        return low | u16() << 16;
    }
    Name name(bool is_32) {
        const std::uint32_t first = is_32 ? u16() : u8();
        if (first == (is_32 ? 0xFFFFu : 0xFFu)) return static_cast<std::uint16_t>(u16());
        std::string out;
        for (std::uint32_t c = first; c != 0; c = is_32 ? u16() : u8()) out += static_cast<char>(c);
        return out;
    }
    ByteView bytes(std::size_t count) {
        has_failed_ |= count > bytes_.size() - at_;
        const ByteView out = bytes_.subspan(at_, std::min(count, bytes_.size() - at_));
        at_ += out.size();
        return out;
    }
    void align() { at_ = std::min((at_ + 3) / 4 * 4, bytes_.size()); }
    bool at_end() const { return at_ >= bytes_.size(); }
    bool has_failed() const { return has_failed_; }

private:
    ByteView bytes_;
    std::size_t at_ = 0;
    bool has_failed_ = false;
};

}  // namespace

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

std::optional<std::vector<Entry>> entries_of(ByteView file, bool is_32) {
    std::vector<Entry> out;
    Cursor in(file);
    while (!in.at_end()) {
        Entry e;
        std::uint32_t size = 0;
        if (is_32) {
            size = in.u32();
            in.u32();                               // (the header's size)
        }
        e.heading.kind = in.name(is_32);
        e.heading.name = in.name(is_32);
        if (is_32) {
            in.align();
            in.u32();
        }
        e.heading.memory = static_cast<std::uint16_t>(in.u16());
        if (is_32) {
            e.heading.language = static_cast<std::uint16_t>(in.u16());
            e.heading.version = in.u32();
            e.heading.characteristics = in.u32();
        } else {
            size = in.u32();
        }
        e.data = in.bytes(size);
        if (is_32) in.align();
        if (in.has_failed()) return std::nullopt;
        if (!is_32 || e.heading.kind != Name(std::uint16_t{0})) out.push_back(std::move(e));
    }
    return out;
}

bool is_open_watcoms(ByteView file) {
    constexpr std::array<std::uint8_t, 8> kBegin{0xD7, 0xC1, 0xD4, 0xC3, 0xCF, 0xCD, 0xD2, 0xC3};
    return file.size() >= kBegin.size() && std::ranges::equal(file.first(kBegin.size()), kBegin);
}

}  // namespace cb::build::rc
