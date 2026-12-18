#include "formats/x360_module_image.hpp"

#include <algorithm>
#include <cstring>
#include <exception>
#include <format>
#include <utility>

#include "core/error.hpp"
#include "core/fs.hpp"
#include "formats/xex/src/basefile.h"
#include "formats/xex/src/xex_file.h"

namespace cb::formats::x360image {

namespace {

constexpr std::string_view kReader = "x360 module image";

std::uint32_t be32_at(const Bytes& image, std::uint32_t base, std::uint32_t address) {
    if (address < base || address - base > image.size() || image.size() - (address - base) < 4)
        throw FormatError(kReader, address, "an address outside the image");
    const std::uint8_t* p = image.data() + (address - base);
    return std::uint32_t(p[0]) << 24 | std::uint32_t(p[1]) << 16 | std::uint32_t(p[2]) << 8 | p[3];
}

// Little-endian writer and reader of the file's fields.
struct Writer {
    Bytes out;
    void u8(std::uint32_t v) { out.push_back(static_cast<std::uint8_t>(v)); }
    void u16(std::uint32_t v) {
        for (int i = 0; i < 2; ++i) out.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
    }
    void u32(std::uint32_t v) {
        for (int i = 0; i < 4; ++i) out.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
    }
    void bytes(ByteView b) { out.insert(out.end(), b.begin(), b.end()); }
};

struct Reader {
    ByteView in;
    std::size_t at = 0;
    void need(std::size_t n) const {
        if (in.size() - at < n) throw FormatError(kReader, at, "the file ends early");
    }
    std::uint32_t u8() {
        need(1);
        return in[at++];
    }
    std::uint32_t u16() {
        need(2);
        const std::uint32_t v = in[at] | std::uint32_t(in[at + 1]) << 8;
        at += 2;
        return v;
    }
    std::uint32_t u32() {
        need(4);
        const std::uint32_t v = in[at] | std::uint32_t(in[at + 1]) << 8 | std::uint32_t(in[at + 2]) << 16 | std::uint32_t(in[at + 3]) << 24;
        at += 4;
        return v;
    }
    Bytes bytes(std::size_t n) {
        need(n);
        Bytes b(in.begin() + static_cast<std::ptrdiff_t>(at), in.begin() + static_cast<std::ptrdiff_t>(at + n));
        at += n;
        return b;
    }
};

}  // namespace

ModuleImage from_xex(const ::xex::XexFile& x) {
    ModuleImage m;
    const auto header = [&x](std::uint32_t key, std::uint32_t absent) {
        const ::xex::OptionalHeader* h = x.find_header(key);
        return h ? h->value : absent;
    };
    m.header.assign(x.raw().begin(), x.raw().begin() + x.data_offset());
    // System DLLs have no entry point (they are entered through their exports); resource-only modules (huduiskin.xex) no image
    // base header: the security info's load address.
    m.entry_point = header(::xex::kHdrEntryPoint, 0);
    m.image_base = x.image_base().value_or(x.security().load_address);
    m.image_size = x.security().image_size;
    m.default_stack_size = header(::xex::kHdrDefaultStackSize, 0x40000);
    if (m.image_base == 0) throw FormatError(kReader, 0, "the XEX has no image base");
    if (const auto id = x.execution_id()) m.title_id = id->title_id;
    if (const auto tls = x.tls_info()) {
        m.tls_slots = tls->slot_count;
        m.tls_raw_data_address = tls->raw_data_address;
        m.tls_data_size = tls->data_size;
        m.tls_raw_data_size = tls->raw_data_size;
    }

    const std::uint16_t compression = x.compression_type().value_or(0);
    if (!x.find_header(::xex::kHdrFileFormatInfo) || (compression != ::xex::kCompBasic && compression != ::xex::kCompNormal))
        throw FormatError(kReader, 0, std::format("not a module image (compression {}: a patch, or no file format)", compression));
    std::vector<std::uint8_t> image;
    try {
        image = ::xex::reconstruct_basefile(x);
    } catch (const std::exception& e) {
        throw FormatError(kReader, 0, std::string("cannot decode the image: ") + e.what());
    }
    if (image.size() != m.image_size) throw FormatError(kReader, 0, "the image's blocks exceed its size");
    m.image.assign(image.begin(), image.end());

    // Imports: each record is a guest address holding (type << 24 | ordinal); type != 0 marks a function's thunk. A library can
    // have several import blocks (dash.xex: xam.xex twice), so records merge by (library, ordinal) across blocks.
    std::map<std::pair<std::string, std::uint16_t>, Import> by_ordinal;
    for (const ::xex::ImportLibrary& lib : x.import_libraries()) {
        if (lib.name.empty()) throw FormatError(kReader, 0, "an import library block names no library");
        for (const std::uint32_t record : lib.records) {
            const std::uint32_t value = be32_at(m.image, m.image_base, record);
            Import& imp = by_ordinal[{lib.name, static_cast<std::uint16_t>(value & 0xFFFF)}];
            imp.library = lib.name;
            imp.ordinal = static_cast<std::uint16_t>(value & 0xFFFF);
            std::uint32_t& field = value >> 24 ? imp.thunk : imp.slot;
            if (field != 0) throw FormatError(kReader, record, std::format("{} ordinal {} is imported twice", lib.name, imp.ordinal));
            field = record;
        }
    }
    for (auto& [key, imp] : by_ordinal) m.imports.push_back(std::move(imp));

    // Exports (security info -> export table in the image): +0x20 the addresses' high half, +0x24 count, +0x28 ordinal base,
    // +0x2C the offsets; an export's address is (high << 16) + offset, 0 = none. (The PE's .edata is stale in system modules.)
    if (const std::uint32_t table = x.security().export_table) {
        const std::uint32_t high = be32_at(m.image, m.image_base, table + 0x20);
        const std::uint32_t count = be32_at(m.image, m.image_base, table + 0x24);
        const std::uint32_t ordinal_base = be32_at(m.image, m.image_base, table + 0x28);
        if (count > 0x10000) throw FormatError(kReader, table, "an export table of more than 65536 entries");
        for (std::uint32_t i = 0; i < count; ++i)
            if (const std::uint32_t offset = be32_at(m.image, m.image_base, table + 0x2C + i * 4))
                m.exports[static_cast<std::uint16_t>(ordinal_base + i)] = (high << 16) + offset;
    }
    for (const ::xex::Resource& r : x.resources()) m.resources.push_back({r.name.substr(0, 8), r.address, r.size});
    return m;
}

ModuleImage from_xex_bytes(ByteView xex) {
    try {
        return from_xex(::xex::XexFile::parse(std::vector<std::uint8_t>(xex.begin(), xex.end())));
    } catch (const Error&) {
        throw;
    } catch (const std::exception& e) {
        throw FormatError(kReader, 0, std::string("not a readable XEX2 file: ") + e.what());
    }
}

Bytes write(const ModuleImage& m) {
    if (m.image.size() != m.image_size) throw Error("x360 module image: the image is not image_size bytes");
    Writer w;
    w.bytes(ByteView(reinterpret_cast<const std::uint8_t*>(kMagic), sizeof kMagic));
    w.u32(kVersion);
    for (std::uint32_t v : {m.image_base, m.image_size, m.entry_point, m.default_stack_size, m.title_id, m.tls_slots, m.tls_raw_data_address,
                            m.tls_data_size, m.tls_raw_data_size})
        w.u32(v);
    w.u32(static_cast<std::uint32_t>(m.header.size()));
    w.u32(static_cast<std::uint32_t>(m.imports.size()));
    w.u32(static_cast<std::uint32_t>(m.exports.size()));
    w.u32(static_cast<std::uint32_t>(m.resources.size()));
    w.bytes(m.header);
    for (const Import& imp : m.imports) {
        if (imp.library.empty() || imp.library.size() > 255) throw Error("x360 module image: an import library name of 1-255 characters");
        w.u8(static_cast<std::uint32_t>(imp.library.size()));
        w.bytes(as_bytes(imp.library));
        w.u16(imp.ordinal);
        w.u32(imp.slot);
        w.u32(imp.thunk);
    }
    for (const auto& [ordinal, address] : m.exports) {
        w.u16(ordinal);
        w.u32(address);
    }
    for (const Resource& r : m.resources) {
        char name[8] = {};
        std::memcpy(name, r.name.data(), std::min<std::size_t>(r.name.size(), 8));
        w.bytes(ByteView(reinterpret_cast<const std::uint8_t*>(name), 8));
        w.u32(r.address);
        w.u32(r.size);
    }
    w.bytes(m.image);
    return std::move(w.out);
}

ModuleImage read(ByteView data) {
    Reader r{data};
    const Bytes magic = r.bytes(sizeof kMagic);
    if (std::memcmp(magic.data(), kMagic, sizeof kMagic) != 0) throw FormatError(kReader, 0, "not an Xbox 360 module image (.x3m)");
    if (const std::uint32_t version = r.u32(); version != kVersion)
        throw FormatError(kReader, 8, std::format("version {}, and this reader knows version {}", version, kVersion));
    ModuleImage m;
    for (std::uint32_t* v : {&m.image_base, &m.image_size, &m.entry_point, &m.default_stack_size, &m.title_id, &m.tls_slots,
                             &m.tls_raw_data_address, &m.tls_data_size, &m.tls_raw_data_size})
        *v = r.u32();
    const std::uint32_t header_size = r.u32(), imports = r.u32(), exports = r.u32(), resources = r.u32();
    m.header = r.bytes(header_size);
    for (std::uint32_t i = 0; i < imports; ++i) {
        Import imp;
        const Bytes name = r.bytes(r.u8());
        imp.library.assign(name.begin(), name.end());
        imp.ordinal = static_cast<std::uint16_t>(r.u16());
        imp.slot = r.u32();
        imp.thunk = r.u32();
        m.imports.push_back(std::move(imp));
    }
    for (std::uint32_t i = 0; i < exports; ++i) {
        const auto ordinal = static_cast<std::uint16_t>(r.u16());
        m.exports[ordinal] = r.u32();
    }
    for (std::uint32_t i = 0; i < resources; ++i) {
        const Bytes name = r.bytes(8);
        Resource res;
        res.name.assign(name.begin(), name.end());
        res.name.resize(res.name.find('\0') == std::string::npos ? 8 : res.name.find('\0'));
        res.address = r.u32();
        res.size = r.u32();
        m.resources.push_back(std::move(res));
    }
    m.image = r.bytes(m.image_size);
    if (r.at != data.size()) throw FormatError(kReader, r.at, "bytes after the image");
    return m;
}

void convert(const std::filesystem::path& xex, const std::filesystem::path& out) {
    const ModuleImage m = from_xex_bytes(fs::read_file(xex));
    if (out.has_parent_path()) fs::make_dirs(out.parent_path());
    fs::write_file(out, write(m));
}

}  // namespace cb::formats::x360image
