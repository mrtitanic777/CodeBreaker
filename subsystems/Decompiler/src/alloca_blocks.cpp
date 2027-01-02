// decompile/alloca_blocks.cpp -- see alloca_blocks.hpp.
#include "decompile/alloca_blocks.hpp"

#include <algorithm>
#include <format>
#include <map>

#include "core/fs.hpp"

namespace cb::decompile::allocas {

namespace {

constexpr Va kBehindTries = 0x300000;   // (the memory of tries:: and catches:: begins at the same place)

std::uint32_t dword(const std::uint8_t* d) { return static_cast<std::uint32_t>(d[0]) | (static_cast<std::uint32_t>(d[1]) << 8) | (static_cast<std::uint32_t>(d[2]) << 16) | (static_cast<std::uint32_t>(d[3]) << 24); }

void branch(Bytes& out, std::uint8_t opcode, Va at, Va to) {
    out.push_back(opcode);
    const auto rel = static_cast<std::uint32_t>(to - at - 5);
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<std::uint8_t>(rel >> (8 * i)));
}

// `mov register, esp` or `mov [ebp + n], esp`: its size, 0 for another, and where it keeps the place.
struct Taken {
    std::size_t at = 0, size = 0;
    bool system = false;   // [ebp - 18h], where a function with a `__try` keeps its ESP
};
Taken taken(const std::uint8_t* d, std::size_t at, std::size_t n) {
    if (at + 2 <= n && ((d[at] == 0x8B && (d[at + 1] & 0xC7) == 0xC4) || (d[at] == 0x89 && (d[at + 1] & 0xF8) == 0xE0))) return {at, 2, false};
    if (at + 3 <= n && d[at] == 0x89 && d[at + 1] == 0x65) return {at, 3, d[at + 2] == 0xE8};
    if (at + 6 <= n && d[at] == 0x89 && d[at + 1] == 0xA5) return {at, 6, false};
    return {};
}

// The size of a load between the call and that, `mov ecx, [esi + n]` or `movzx edi, word ptr [ebp + n]`, which has nothing to do with EAX or ESP; 0 for anything else.
std::size_t load_between(const std::uint8_t* d, std::size_t at, std::size_t n) {
    const std::size_t opcode = at + 2 <= n && d[at] == 0x8B ? 1 : at + 3 <= n && d[at] == 0x0F && (d[at + 1] == 0xB7 || d[at + 1] == 0xB6) ? 2 : 0;
    if (opcode == 0 || at + opcode >= n) return 0;
    const std::uint8_t modrm = d[at + opcode], mod = modrm >> 6, reg = (modrm >> 3) & 7, base = modrm & 7;
    if (reg == 0 || reg == 4 || base == 0 || base == 4 || mod == 3 || (mod == 0 && base == 5)) return 0;
    return opcode + 1 + (mod == 1 ? 1 : mod == 2 ? 4 : 0);
}

}  // namespace

Shown show(const formats::pe::Image& image, const std::set<Va>& probes, const std::filesystem::path& outdir) {
    Shown out;
    if (probes.empty()) return out;
    const Va base = static_cast<Va>(image.header().image_base);
    Va end = 0;
    for (const formats::pe::Section& s : image.sections()) end = std::max(end, base + static_cast<Va>(s.virtual_address) + static_cast<Va>(std::max(s.virtual_size, s.raw_size)));
    const Va memory = ((end + 0xFFFFF) & ~Va{0xFFFF}) + kBehindTries;
    if (memory + 0x100000 >= 0xE0000000) return out;   // (the decompiler keeps the imports there)
    Bytes code{0xC2, 0x04, 0x00, 0x90};                // _alloca: ret 4
    std::map<Va, Bytes> shown;
    for (const formats::pe::Section& s : image.sections()) {
        if ((s.characteristics & 0x20000000) == 0) continue;
        const auto bytes = image.read_rva(s.virtual_address, std::min(s.virtual_size == 0 ? s.raw_size : s.virtual_size, s.raw_size));
        if (!bytes) continue;
        const std::uint8_t* d = bytes->data();
        const std::size_t n = bytes->size();
        const Va start = base + static_cast<Va>(s.virtual_address);
        for (std::size_t i = 5; i + 5 < n; ++i) {
            const Va at = start + static_cast<Va>(i);
            if (d[i] != 0xE8 || !probes.contains(static_cast<Va>(static_cast<std::uint32_t>(at + 5 + static_cast<Va>(static_cast<std::int32_t>(dword(d + i + 1))))))) continue;
            if (d[i - 5] == 0xB8) continue;   // (mov eax, size: the frame of a function with a large one)
            std::size_t next = i + 5;
            for (int k = 0; k < 2 && taken(d, next, n).size == 0; ++k) next += load_between(d, next, n);
            std::vector<Taken> all;
            for (Taken t = taken(d, next, n); t.size != 0; t = taken(d, next, n)) {
                all.push_back(t);
                next += t.size;
            }
            if (all.size() > 1) std::erase_if(all, [](const Taken& t) { return t.system; });
            if (all.empty()) continue;
            const Va there = memory + static_cast<Va>(code.size());
            code.push_back(0x50);   // push eax / call _alloca / jmp back
            branch(code, 0xE8, there + 1, memory);
            branch(code, 0xE9, there + 6, at + 5);
            Bytes jump;
            branch(jump, 0xE9, at, there);
            shown.emplace(at, std::move(jump));
            for (const Taken& t : all) {   // the same of EAX
                Bytes same(d + t.at, d + t.at + t.size);
                same[1] = static_cast<std::uint8_t>(same[0] == 0x8B ? same[1] & ~0x07 : same[1] & ~0x38);
                shown.emplace(start + static_cast<Va>(t.at), std::move(same));
            }
            out.places.push_back(at);
        }
    }
    if (out.places.empty()) return out;
    const std::filesystem::path file = outdir / "allocas.bin";
    Bytes all;
    const auto line = [&](Va at, const Bytes& b) {
        out.lines.push_back(std::format("bytes\t{:x}\t{}\t{:x}\t{:x}", at, fs::to_text(std::filesystem::absolute(file).lexically_normal().make_preferred()), all.size(), b.size()));
        all.insert(all.end(), b.begin(), b.end());
    };
    for (const auto& [at, b] : shown) line(at, b);
    line(memory, code);
    out.lines.push_back(std::format("F\t{:x}\t{}\t4", memory, kAlloca));
    fs::write_file(file, all);
    return out;
}

}  // namespace cb::decompile::allocas
