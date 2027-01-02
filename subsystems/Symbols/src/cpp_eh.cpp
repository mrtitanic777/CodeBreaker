// symbols/cpp_eh.cpp -- see cpp_eh.hpp.
#include "symbols/cpp_eh.hpp"

#include <algorithm>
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
            if (const auto n = m.u32(va + 20), at = m.u32(va + 24); n && at && *n <= 65536)
                for (std::uint32_t i = 0; i < *n; ++i) {
                    const auto ip = m.u32(std::uint64_t{*at} + 8ull * i), st = m.u32(std::uint64_t{*at} + 8ull * i + 4);
                    if (!ip || !st) break;
                    f.ip_states.emplace_back(*ip, static_cast<std::int32_t>(*st));
                }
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
                        if (decorated.size() < 2 || decorated[0] != '.') ok = false;
                        hd.decorated = decorated;
                        if (const auto name = demangle::type_name(decorated)) hd.type = *name;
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

std::set<std::uint64_t> cleanups(const formats::pe::Image& image) {
    std::set<std::uint64_t> out;
    if (image.header().machine != kMachineX86) return out;
    const Memory m(image);
    const auto sections = image.sections();
    const auto in_code = [&](std::uint64_t va) {
        return std::ranges::any_of(sections, [&](const formats::pe::Section& s) {
            return s.is_code() && va >= m.base + s.virtual_address && va < m.base + s.virtual_address + std::max<std::uint64_t>(s.virtual_size, image.section_data(s).size());
        });
    };
    for (const formats::pe::Section& s : sections) {   // (a linker told to put the constants with the code: the tables are there too)
        const std::size_t size = image.section_data(s).size();
        for (std::size_t k = 0; k + 20 <= size; k += 4) {
            const std::uint64_t va = m.base + s.virtual_address + k;
            const auto magic = m.u32(va);
            if (!magic || *magic < 0x19930520 || *magic > 0x19930522) continue;
            const auto states = m.u32(va + 4), map = m.u32(va + 8);
            if (!states || !map || *states == 0 || *states > 4096) continue;
            std::set<std::uint64_t> actions;
            bool ok = true;
            for (std::uint32_t n = 0; n < *states && ok; ++n) {
                const auto to = m.u32(std::uint64_t{*map} + 8ull * n), action = m.u32(std::uint64_t{*map} + 8ull * n + 4);
                ok = to && action && (*to == 0xFFFFFFFF || *to < *states) && (*action == 0 || in_code(*action));
                if (ok && *action != 0) actions.insert(*action);
            }
            if (ok) out.merge(actions);
        }
    }
    return out;
}

std::map<std::uint64_t, std::uint64_t> destructors(const formats::pe::Image& image) {
    std::map<std::uint64_t, std::uint64_t> out;
    const Memory m(image);
    const auto sections = image.sections();
    for (const std::uint64_t piece : cleanups(image)) {
        // (what puts the object's address in ECX, and the jump: `lea` or `mov ecx, [ebp + n]`, `add ecx, n`, each with a byte or four. Code built without
        // optimisation calls it and returns: `lea ecx, [ebp-10h] / call ~Words / ret`, as 73 destructors of Windows 95's WB32 are reached)
        for (std::uint64_t at = piece; at < piece + 24;) {
            const auto code = image.read_rva(at - m.base, 6);
            if (!code || code->size() < 6) break;
            const std::uint8_t op = (*code)[0], modrm = (*code)[1];
            if (op == 0xE9 || (op == 0xE8 && at != piece && (*code)[5] == 0xC3)) {
                const std::uint32_t to = static_cast<std::uint32_t>(at) + 5 + ((*code)[1] | (*code)[2] << 8 | (*code)[3] << 16 | static_cast<std::uint32_t>((*code)[4]) << 24);
                if (std::ranges::any_of(sections, [&](const auto& s) { return s.is_code() && to >= m.base + s.virtual_address && to < m.base + s.virtual_address + s.virtual_size; }))
                    out.emplace(piece, to);
                break;
            }
            if (((op == 0x8D || op == 0x8B) && modrm == 0x4D) || (op == 0x83 && modrm == 0xC1)) at += 3;
            else if (((op == 0x8D || op == 0x8B) && modrm == 0x8D) || (op == 0x81 && modrm == 0xC1)) at += 6;
            else break;
        }
    }
    return out;
}

}  // namespace cb::symbols::cpp_eh::x86

namespace cb::symbols::cpp_eh::x64 {

namespace {

constexpr std::uint16_t kMachineX64 = 0x8664;

// A reader of the compressed stream: a number is 1 to 5 bytes, the count of the bytes in the low bits of the first (xxxxxxx0, xxxxxx01,
// xxxxx011, xxxx0111, xxxx1111 and four more bytes).
struct Stream {
    const formats::pe::Image& image;
    std::uint64_t at;
    bool ok = true;
    std::uint8_t byte() {
        const auto b = image.read_rva(at, 1);
        if (!b || b->empty()) {
            ok = false;
            return 0;
        }
        ++at;
        return (*b)[0];
    }
    std::uint32_t u32() {
        const auto b = image.read_rva(at, 4);
        if (!b || b->size() < 4) {
            ok = false;
            return 0;
        }
        at += 4;
        return static_cast<std::uint32_t>((*b)[0] | ((*b)[1] << 8) | ((*b)[2] << 16)) | (static_cast<std::uint32_t>((*b)[3]) << 24);
    }
    std::uint32_t number() {
        const std::uint8_t first = byte();
        if ((first & 1) == 0) return first >> 1;
        if ((first & 3) == 1) return (first | (std::uint32_t{byte()} << 8)) >> 2;
        if ((first & 7) == 3) {
            const std::uint32_t b1 = byte(), b2 = byte();
            return (first | (b1 << 8) | (b2 << 16)) >> 3;
        }
        if ((first & 15) == 7) {
            const std::uint32_t b1 = byte(), b2 = byte(), b3 = byte();
            return (first | (b1 << 8) | (b2 << 16) | (b3 << 24)) >> 4;
        }
        return u32();
    }
};

std::string type_name(const formats::pe::Image& image, std::uint32_t rva) {
    if (rva == 0) return {};
    std::string decorated;
    for (std::uint64_t at = std::uint64_t{rva} + 16; decorated.size() < 512; ++at) {
        const auto b = image.read_rva(at, 1);
        if (!b || b->empty() || (*b)[0] == 0) break;
        decorated.push_back(static_cast<char>((*b)[0]));
    }
    if (decorated.size() < 2 || decorated[0] != '.') return {};
    return decorated;
}

std::string readable(const std::string& decorated) {
    if (decorated.empty()) return {};
    if (const auto name = demangle::type_name(decorated)) return *name;
    return decorated;
}

}  // namespace

Functions find(const formats::pe::Image& image) {
    Functions out;
    if (image.header().machine != kMachineX64) return out;
    for (const formats::pe::RuntimeFunction& rf : image.runtime_functions()) {
        if (rf.chained) continue;
        Stream s{image, rf.unwind};
        const std::uint8_t flags = static_cast<std::uint8_t>(s.byte() >> 3);
        s.byte();
        const std::uint8_t codes = s.byte();
        if ((flags & 1) == 0 || !s.ok) continue;
        s.at = std::uint64_t{rf.unwind} + 4 + ((codes + 1u) & ~1u) * 2u;
        s.u32();   // (the handler: __CxxFrameHandler4's stub)
        const std::uint32_t info = s.u32();
        if (!s.ok || info == 0) continue;
        Stream f{image, info};
        const std::uint8_t header = f.byte();
        if (!f.ok || header == 0x22 || header == 0x20 || (header & 0x80) != 0) continue;   // (a FuncInfo of the older form starts with its magic number)
        if (header & 0x4) f.number();                    // BBT flags
        if (header & 0x8) f.u32();                       // the unwind map
        std::uint32_t try_map = 0;
        if (header & 0x10) try_map = f.u32();
        const std::uint32_t ip_map = f.u32();
        if (!f.ok || try_map == 0) continue;
        Function fn;
        fn.begin = rf.begin;
        fn.end = rf.end;
        fn.info = info;
        Stream t{image, try_map};
        const std::uint32_t tries = t.number();
        bool ok = t.ok && tries > 0 && tries < 256;
        for (std::uint32_t i = 0; i < tries && ok; ++i) {
            TryBlock b;
            const std::uint32_t low = t.number(), high_delta = t.number(), catch_delta = t.number();
            const std::uint32_t array = t.u32();
            b.low = static_cast<std::int32_t>(low);
            b.high = static_cast<std::int32_t>(low + high_delta);
            b.catch_high = static_cast<std::int32_t>(low + high_delta + catch_delta);
            Stream h{image, array};
            const std::uint32_t n = h.number();
            if (!t.ok || !h.ok || n == 0 || n > 64) {
                ok = false;
                break;
            }
            for (std::uint32_t k = 0; k < n && ok; ++k) {
                const std::uint8_t hh = h.byte();
                Handler hd;
                if (hh & 1) hd.adjectives = h.number();
                if (hh & 2) {
                    hd.decorated = type_name(image, h.u32());
                    hd.type = readable(hd.decorated);
                }
                if (hh & 4) hd.object = static_cast<std::int32_t>(h.number());
                hd.handler = h.u32();
                // where the funclet's return goes on: none, one RVA, one number (an offset in the function) or two of them
                switch ((hh >> 3) & 3) {
                    case 1: hd.continuation = h.u32(); break;
                    case 2: hd.continuation = rf.begin + h.number(); break;
                    case 3:
                        hd.continuation = rf.begin + h.number();
                        h.number();
                        break;
                    default: break;
                }
                if (!h.ok) ok = false;
                b.handlers.push_back(std::move(hd));
            }
            fn.tries.push_back(std::move(b));
        }
        if (!ok) continue;
        Stream p{image, ip_map};
        const std::uint32_t entries = p.number();
        std::uint64_t ip = rf.begin;
        for (std::uint32_t i = 0; i < entries && p.ok; ++i) {
            ip += p.number();
            fn.ip_states.emplace_back(ip, static_cast<std::int32_t>(p.number()) - 1);
        }
        out.functions.push_back(std::move(fn));
    }
    return out;
}

}  // namespace cb::symbols::cpp_eh::x64
