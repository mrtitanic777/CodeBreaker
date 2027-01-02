// formats/uefi_parts.hpp -- what the reader (uefi.cpp) and the writer (uefi_write.cpp) of UEFI firmware both know of its structures.
#pragma once

#include <cstdint>
#include <format>
#include <string>
#include <string_view>

#include "core/bytes.hpp"
#include "formats/read.hpp"

namespace cb::formats::uefi::parts {

inline constexpr std::string_view kReader = "uefi";
inline constexpr std::size_t kGuid = 16;
inline constexpr std::size_t kVolumeHead = 56;           // without the block map
inline constexpr std::size_t kMarkAt = 40;               // "_FVH"
inline constexpr std::size_t kFileHead = 24, kLargeFileHead = 32;
inline constexpr unsigned kDeepest = 24;                 // sections in volumes in sections ...
inline constexpr std::uint64_t kMostUnpacked = std::uint64_t{1} << 30;   // of one image, all packed sections together

// File types.
inline constexpr std::uint8_t kRaw = 0x01, kDriver = 0x07, kPad = 0xF0;
// Section types.
inline constexpr std::uint8_t kCompression = 0x01, kGuided = 0x02, kPe32 = 0x10, kPic = 0x11, kTe = 0x12, kDxeDepends = 0x13, kVersion = 0x14, kUserName = 0x15,
                       kCompatibility16 = 0x16, kVolumeImage = 0x17, kFreeformGuid = 0x18, kRawData = 0x19, kPeiDepends = 0x1B, kMmDepends = 0x1C;

inline constexpr std::string_view kFfs2 = "8c8ce578-8a3d-4f1c-9935-896185c32dd3", kFfs3 = "5473c07a-3dcb-4dca-bd6f-1e9689e7349a";
inline constexpr std::string_view kGuidLzma = "ee4e5898-3914-4259-9d6e-dc7bd79403cf", kGuidLzmaX86 = "d42ae6bd-1352-4bfb-909a-ca72a6eae889",
                           kGuidTiano = "a31280ad-481e-41b6-95e8-127f4c984779", kGuidGzip = "1d301fe9-be79-4353-91c2-d23bc959ae0c",
                           kGuidZlibAmd = "ce3233f5-2cd6-4d87-9152-4a238bb6d1c4", kGuidBrotli = "3d532050-5cda-4fd0-879e-0f7f630d5afb",
                           kGuidCrc32 = "fc1bcdb0-7d31-49aa-936a-a4600d9dd083", kGuidSigned = "a7717414-c616-4977-9420-844712a735bf";

inline std::string guid_at(ByteView d, std::uint64_t at) {
    const ByteView g = slice(d, at, kGuid, kReader);
    return std::format("{:08x}-{:04x}-{:04x}-{:02x}{:02x}-{:02x}{:02x}{:02x}{:02x}{:02x}{:02x}", le32(g, 0), le16(g, 4), le16(g, 6), g[8], g[9], g[10], g[11], g[12], g[13],
                       g[14], g[15]);
}

inline std::uint64_t align_up(std::uint64_t v, std::uint64_t a) { return (v + a - 1) / a * a; }

inline std::uint32_t u24(ByteView d, std::uint64_t at) {
    const ByteView b = slice(d, at, 3, kReader);
    return b[0] | b[1] << 8 | static_cast<std::uint32_t>(b[2]) << 16;
}

// A volume's header at `at`: its mark, a revision there is, and words that add up to 0.
inline bool is_volume(ByteView d, std::uint64_t at) {
    if (at > d.size() || d.size() - at < kVolumeHead || !starts_with(d, at + kMarkAt, "_FVH")) return false;
    const ByteView v = d.subspan(at);
    const std::uint64_t length = le64(v, 32);
    const std::uint16_t head = le16(v, 48);
    if (v[55] != 1 && v[55] != 2) return false;
    if (head < kVolumeHead || head % 2 != 0 || head > v.size() || length < head) return false;
    std::uint16_t sum = 0;
    for (std::size_t k = 0; k < head; k += 2) sum = static_cast<std::uint16_t>(sum + le16(v, k));
    return sum == 0;
}

}  // namespace cb::formats::uefi::parts
