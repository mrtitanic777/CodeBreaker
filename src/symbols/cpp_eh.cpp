// symbols/cpp_eh.cpp -- see cpp_eh.hpp.
#include "symbols/cpp_eh.hpp"

#include <optional>

#include "symbols/demangle.hpp"

namespace cb::symbols::cpp_eh::x86 {

namespace {

constexpr std::uint16_t kMachineX86 = 0x14c;

struct Memory {
    std::uint64_t base = 0;
    struct Piece {
        std::uint64_t rva = 0;
        ByteView bytes;
    };
    std::vector<Piece> pieces;
    explicit Memory(const formats::pe::Image& image) : base(image.header().image_base) {
        for (const formats::pe::Section& s : image.sections()) pieces.push_back({s.virtual_address, image.section_data(s)});
    }
    std::optional<std::uint32_t> u32(std::uint64_t va) const {
        if (va < base) return std::nullopt;
        const std::uint64_t rva = va - base;
        for (const Piece& p : pieces)
            if (rva >= p.rva && rva + 4 <= p.rva + p.bytes.size()) {
                const std::size_t at = static_cast<std::size_t>(rva - p.rva);
                return static_cast<std::uint32_t>(p.bytes[at] | (p.bytes[at + 1] << 8) | (p.bytes[at + 2] << 16)) | (static_cast<std::uint32_t>(p.bytes[at + 3]) << 24);
            }
        return std::nullopt;
    }
    std::string text(std::uint64_t va) const {
        std::string out;
        if (va < base) return out;
        const std::uint64_t rva = va - base;
        for (const Piece& p : pieces)
            if (rva >= p.rva && rva < p.rva + p.bytes.size()) {
                for (std::size_t at = static_cast<std::size_t>(rva - p.rva); at < p.bytes.size() && p.bytes[at] != 0 && out.size() < 512; ++at) out.push_back(static_cast<char>(p.bytes[at]));
                break;
            }
        return out;
    }
};

}  // namespace

Functions find(const formats::pe::Image& image) {
    Functions out;
    if (image.header().machine != kMachineX86) return out;
    const Memory m(image);
    for (const formats::pe::Section& s : image.sections()) {
        if (s.is_code()) continue;
        const ByteView d = image.section_data(s);
        for (std::size_t k = 0; k + 36 <= d.size(); k += 4) {
            const std::uint64_t va = m.base + s.virtual_address + k;
            const auto magic = m.u32(va);
            if (!magic || *magic < 0x19930520 || *magic > 0x19930522) continue;
            const auto states = m.u32(va + 4), tries = m.u32(va + 12), table = m.u32(va + 16);
            if (!states || !tries || !table || *tries == 0 || *tries > 256 || *states > 4096) continue;
            Function f;
            f.info = va;
            f.states = static_cast<std::int32_t>(*states);
            bool ok = true;
            for (std::uint32_t t = 0; t < *tries && ok; ++t) {
                const std::uint64_t at = std::uint64_t{*table} + 20ull * t;
                const auto low = m.u32(at), high = m.u32(at + 4), catch_high = m.u32(at + 8), n = m.u32(at + 12), array = m.u32(at + 16);
                if (!low || !high || !catch_high || !n || !array || *n == 0 || *n > 64) {
                    ok = false;
                    break;
                }
                TryBlock b;
                b.low = static_cast<std::int32_t>(*low);
                b.high = static_cast<std::int32_t>(*high);
                b.catch_high = static_cast<std::int32_t>(*catch_high);
                for (std::uint32_t h = 0; h < *n && ok; ++h) {
                    const std::uint64_t ha = std::uint64_t{*array} + 16ull * h;
                    const auto adj = m.u32(ha), type = m.u32(ha + 4), object = m.u32(ha + 8), code = m.u32(ha + 12);
                    if (!adj || !type || !object || !code) {
                        ok = false;
                        break;
                    }
                    Handler hd;
                    hd.adjectives = *adj;
                    hd.object = static_cast<std::int32_t>(*object);
                    hd.handler = *code;
                    if (*type != 0) {
                        const std::string decorated = m.text(std::uint64_t{*type} + 8);
                        if (decorated.size() < 5 || decorated.substr(0, 3) != ".?A") ok = false;
                        else if (const auto name = demangle::type_name(decorated)) hd.type = *name;
                        else hd.type = decorated;
                    }
                    b.handlers.push_back(std::move(hd));
                }
                f.tries.push_back(std::move(b));
            }
            if (ok) out.functions.push_back(std::move(f));
        }
    }
    return out;
}

}  // namespace cb::symbols::cpp_eh::x86
