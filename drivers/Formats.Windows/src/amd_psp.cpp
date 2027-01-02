// formats/amd_psp.cpp -- see amd_psp.hpp.
#include "formats/amd_psp.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <optional>
#include <string_view>
#include <utility>

#include "core/error.hpp"
#include "formats/deflate.hpp"
#include "formats/read.hpp"

namespace cb::formats::amd_psp {

namespace {

constexpr std::string_view kReader = "amd_psp";
constexpr std::array<std::string_view, 4> kMarks = {"$PSP", "$PL2", "$BHD", "$BL2"};
constexpr std::size_t kDirectoryHead = 16;
constexpr std::uint32_t kMostEntries = 512;
constexpr std::size_t kEntryHead = 0x100;
constexpr std::uint32_t kIsValue = 0xFFFFFFFF;   // the size of an entry that is a value

std::uint32_t fletcher32(ByteView words) {
    std::uint32_t a = 0xFFFF, b = 0xFFFF;
    for (std::size_t at = 0; at + 1 < words.size(); at += 2) {
        a += le16(words, at);
        a = (a & 0xFFFF) + (a >> 16);
        b += a;
        b = (b & 0xFFFF) + (b >> 16);
    }
    a = (a & 0xFFFF) + (a >> 16);
    b = (b & 0xFFFF) + (b >> 16);
    return b << 16 | a;
}

// Where an entry's bytes are. The two highest bits of its location say what it counts from: 0 the chip's place in memory (the 16 MB below
// 4 GB) or the image's start, 1 the image's start, 2 the directory.
std::optional<std::uint64_t> place(std::uint64_t location, std::uint64_t directory, std::uint64_t size, std::uint64_t image) {
    std::uint64_t at = location & ((std::uint64_t{1} << 62) - 1);
    switch (location >> 62) {
        case 0:
            if (at >= 0xFF000000 && at <= 0xFFFFFFFF) at &= 0xFFFFFF;
            break;
        case 1: break;
        case 2: at += directory; break;
        default: return std::nullopt;
    }
    if (at > image || image - at < size) return std::nullopt;
    return at;
}

// What the 256-byte header says; the data unpacked when it is packed.
void read_header(Entry& e) {
    const ByteView stored(e.data);
    if (stored.size() < kEntryHead) return;
    const bool marked = starts_with(stored, 0x10, "$PS1");
    const auto packed_at = [&](std::uint32_t size) { return size > 2 && size <= stored.size() - kEntryHead && stored[kEntryHead] == 0x78; };
    std::uint32_t packed = 0;
    if (marked) {
        e.encrypted = le32(stored, 0x18) == 1;
        e.version = std::format("{:X}.{:X}.{:X}.{:X}", stored[0x63], stored[0x62], stored[0x61], stored[0x60]);
        if (le32(stored, 0x48) == 1) packed = le32(stored, 0x54);
    } else if (packed_at(le32(stored, 0x14)) && std::all_of(stored.begin(), stored.begin() + 0x14, [](std::uint8_t b) { return b == 0; })) {
        packed = le32(stored, 0x14);   // (the main processor's start volume: the packed size alone)
    }
    if (packed == 0 || e.encrypted) return;
    if (!packed_at(packed)) {
        e.problem = "said to be packed, and is not";
        return;
    }
    deflate::Inflated out = deflate::inflate_all(stored.subspan(kEntryHead, packed));
    if (out.status != deflate::Status::end) {
        e.problem = "its packed data is damaged";
        return;
    }
    e.packed = true;
    e.data = std::move(out.data);
}

Directory read_directory(ByteView image, std::uint64_t at, std::string_view mark, std::uint32_t count, std::size_t entry_size) {
    Directory d;
    d.offset = at;
    d.mark = mark;
    for (std::uint32_t k = 0; k < count; ++k) {
        const ByteView raw = slice(image, at + kDirectoryHead + k * entry_size, entry_size, kReader);
        Entry e;
        e.type = raw[0];
        e.subprogram = raw[1];
        e.flags = le16(raw, 2);
        e.size = le32(raw, 4);
        e.location = le64(raw, 8);
        if (entry_size == 24) e.memory = le64(raw, 16);
        e.is_value = e.size == kIsValue;
        if (!e.is_value && e.size != 0) {
            // (the start volume's size is the one it has unpacked: as much as there is before the image's end is enough)
            const std::uint64_t least = d.mark[1] == 'B' && e.type == 0x62 ? std::min<std::uint64_t>(e.size, kEntryHead) : e.size;
            if (const auto where = place(e.location, at, least, image.size())) {
                e.present = true;
                e.offset = *where;
                const ByteView bytes = clamped(image, *where, e.size);
                e.data.assign(bytes.begin(), bytes.end());
                read_header(e);
            } else {
                e.problem = "outside the image";
            }
        }
        d.entries.push_back(std::move(e));
    }
    return d;
}

// Two BCD digits (0x26 -> 26). 0xFF and other non-decimal nibbles give a number over 99, which the caller reads as "not a date".
std::uint32_t bcd(std::uint8_t byte) { return (byte >> 4) * 10 + (byte & 0x0F); }

// The processor this patch is for, in words; empty when the family/model is not one named here. The market name is in parentheses. The
// microcode equivalence id packs the processor's CPUID as 0x00<hi>0F<lo>, so family 19h is Zen 4 and 1Ah is Zen 5, and the model says the
// design: these are the lines an AM5 desktop board such as this one carries (Raphael, Phoenix, Granite Ridge, Krackan).
std::string_view cpu_codename(std::uint8_t family, std::uint8_t model) {
    if (family == 0x19) {   // Zen 4
        if (model >= 0x10 && model <= 0x1F) return "Genoa / Storm Peak";
        if (model >= 0x60 && model <= 0x6F) return "Raphael (Ryzen 7000 desktop)";
        if (model >= 0x70 && model <= 0x74) return "Phoenix (Ryzen 7040 / 8000G)";
        if (model >= 0x75 && model <= 0x77) return "Hawk Point (Ryzen 8040 / 8000G)";
        if (model >= 0x78 && model <= 0x7F) return "Phoenix 2 (Ryzen 8000 hybrid)";
    } else if (family == 0x1A) {   // Zen 5
        if (model <= 0x0F) return "Turin (server)";
        if (model >= 0x20 && model <= 0x2F) return "Strix Point (Ryzen AI 300)";
        if (model >= 0x40 && model <= 0x4F) return "Granite Ridge (Ryzen 9000 desktop)";
        if (model >= 0x60 && model <= 0x6F) return "Krackan Point (Ryzen AI 300)";
        if (model == 0x70) return "Strix Halo (Ryzen AI Max)";
    }
    return {};
}

}  // namespace

std::optional<Microcode> microcode(ByteView data) {
    const std::size_t at = starts_with(data, 0x10, "$PS1") ? kEntryHead : 0;
    if (data.size() < at + 0x20) return std::nullopt;
    const ByteView h = data.subspan(at);
    // Date: 0x26 0x20 0x06 0x20 -> year 2026, then month and day (whichever ordering is a real month/day).
    const std::uint32_t year = bcd(h[1]) * 100 + bcd(h[0]);
    const std::uint32_t a = bcd(h[2]), b = bcd(h[3]);
    std::uint32_t month = 0, day = 0;
    if (a >= 1 && a <= 12 && b >= 1 && b <= 31) { month = a; day = b; }
    else if (b >= 1 && b <= 12 && a >= 1 && a <= 31) { month = b; day = a; }
    if (month == 0 || year < 2015 || year > 2035) return std::nullopt;   // not a microcode patch header we understand

    Microcode m;
    m.is_signed = at != 0;
    m.date = std::format("{:04}-{:02}-{:02}", year, month, day);
    m.patch_id = le32(h, 0x04);
    m.equivalent = le16(h, 0x18);
    m.cpuid = (static_cast<std::uint32_t>(m.equivalent & 0xFF00) << 8) | 0x0F00 | (m.equivalent & 0x00FF);
    m.family = static_cast<std::uint8_t>(0x0F + ((m.cpuid >> 20) & 0xFF));
    m.model = static_cast<std::uint8_t>(((m.cpuid >> 16 & 0x0F) << 4) | (m.cpuid >> 4 & 0x0F));
    m.stepping = static_cast<std::uint8_t>(m.cpuid & 0x0F);
    const std::string_view named = cpu_codename(m.family, m.model);
    m.processor = named.empty() ? std::format("Family {:02X}h, model {:02X}h", m.family, m.model) : std::string(named);
    const std::size_t paren = named.find(" (");   // the short codename, for a file name: "Granite Ridge"
    m.codename = named.empty() ? std::string() : std::string(named.substr(0, paren));
    return m;
}

std::vector<Directory> directories(ByteView image) {
    std::vector<Directory> out;
    const std::string_view text = as_text(image);
    for (std::size_t at = text.find('$'); at != std::string_view::npos; at = text.find('$', at + 1)) {
        const auto mark = std::find(kMarks.begin(), kMarks.end(), text.substr(at, 4));
        if (mark == kMarks.end() || image.size() - at < kDirectoryHead) continue;
        const std::uint32_t count = le32(image, at + 8);
        const std::size_t entry_size = (*mark)[1] == 'B' ? 24 : 16;
        if (count == 0 || count > kMostEntries || (image.size() - at - kDirectoryHead) / entry_size < count) continue;
        if (fletcher32(image.subspan(at + 8, kDirectoryHead - 8 + count * entry_size)) != le32(image, at + 4)) continue;
        out.push_back(read_directory(image, at, *mark, count, entry_size));
    }
    return out;
}

std::string type_name(const Directory& directory, std::uint8_t type) {
    struct Name {
        std::uint8_t type;
        std::string_view name;
    };
    static constexpr Name kPsp[] = {
        {0x00, "AMD public key"}, {0x01, "PSP boot loader"}, {0x02, "PSP secure OS"}, {0x03, "PSP recovery boot loader"}, {0x04, "PSP stored data"},
        {0x05, "BIOS public key"}, {0x07, "BIOS signature"}, {0x08, "SMU firmware"}, {0x09, "secure debug key"}, {0x0B, "soft fuses"},
        {0x0C, "PSP trustlets"}, {0x0D, "trustlet key"}, {0x12, "SMU firmware 2"}, {0x13, "debug unlock"}, {0x21, "wrapped key"}, {0x22, "token unlock"},
        {0x24, "security policy"}, {0x25, "MP2 firmware"}, {0x28, "system driver"}, {0x30, "AGESA boot loader 0"}, {0x31, "AGESA boot loader 1"},
        {0x32, "AGESA boot loader 2"}, {0x33, "AGESA boot loader 3"}, {0x34, "AGESA boot loader 4"}, {0x35, "AGESA boot loader 5"},
        {0x36, "AGESA boot loader 6"}, {0x37, "AGESA boot loader 7"}, {0x40, "second level directory"}, {0x48, "second level directory A"},
        {0x49, "BIOS directory"}, {0x4A, "second level directory B"}, {0x50, "key database"}, {0x51, "secure OS key database"}};
    static constexpr Name kBios[] = {
        {0x05, "BIOS public key"}, {0x07, "BIOS signature"}, {0x60, "AGESA settings (APCB)"}, {0x61, "AGESA results (APOB)"}, {0x62, "BIOS start volume"},
        {0x63, "AGESA results kept"}, {0x64, "memory training code"}, {0x65, "memory training data"}, {0x66, "processor microcode"},
        {0x68, "AGESA settings backup (APCB)"}, {0x6D, "variables"}, {0x70, "second level directory"}};
    const auto look = [type](const auto& names) {
        for (const Name& n : names)
            if (n.type == type) return std::string(n.name);
        return std::string();
    };
    return directory.mark[1] == 'B' ? look(kBios) : look(kPsp);
}

}  // namespace cb::formats::amd_psp
