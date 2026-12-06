// cb-unity: alone (file-local names that other files in a batch also use)
#include "emulate/r4300.hpp"

#include <algorithm>
#include <format>

#include "core/error.hpp"

namespace cb::emulate::r4300 {

namespace {

constexpr std::size_t kSpSize = 0x2000;
constexpr std::size_t kPifRamSize = 0x40;
constexpr std::uint32_t kSpStatus = 0x04040010;
constexpr std::uint32_t kViCurrent = 0x04400010;
constexpr std::uint32_t kPiDramAddr = 0x04600000;
constexpr std::uint32_t kPiWrLen = 0x0460000C;
constexpr unsigned kViHalfLines = 525;

std::uint64_t mask_to(std::uint64_t v, unsigned size) { return size == 8 ? v : v & ((std::uint64_t{1} << (8 * size)) - 1); }

std::uint64_t read_big(const std::uint8_t* from, unsigned size) {
    std::uint64_t v = 0;
    for (unsigned i = 0; i < size; ++i) v = v << 8 | from[i];
    return v;
}
void write_big(std::uint8_t* to, unsigned size, std::uint64_t value) {
    for (unsigned i = 0; i < size; ++i) to[i] = static_cast<std::uint8_t>(value >> (8 * (size - 1 - i)));
}

const Block* block_of(std::uint32_t physical) {
    for (const Block& b : kBlocks)
        if (physical >= b.lo && physical <= b.hi) return &b;
    return nullptr;
}

}  // namespace

std::string BusAccess::text() const { return std::format("{}{}", kind == Kind::Read ? 'r' : 'w', size); }

std::string Fault::text() const {
    switch (kind) {
        case Kind::NoInstruction: return std::format("no instruction at {:08X}", pc);
        case Kind::NotRun: return "not run: " + mnemonic;
        case Kind::AddressError: return std::format("address error at {:08X}", address);
        case Kind::BusError: return std::format("bus error at {:08X}", address);
        case Kind::TlbMiss: return std::format("tlb miss at {:08X}", address);
        case Kind::Overflow: return "arithmetic overflow";
        case Kind::Trap: return "trap";
        case Kind::Break: return std::format("break {}", code);
        case Kind::Syscall: return "syscall";
    }
    return {};
}

// ---- the bus ---------------------------------------------------------------------------------------------------------

Bus::Bus() : rdram_(kRdramSize, 0), sp_(kSpSize, 0), pif_(kPifRamSize, 0) {}

Bus::Bus(ByteView rdram, ByteView rom) : Bus() {
    if (rdram.size() > kRdramSize) throw UsageError("an RDRAM image is at most 8 MB");
    std::copy(rdram.begin(), rdram.end(), rdram_.begin());
    rom_.assign(rom.begin(), rom.end());
}

void Bus::map(std::uint32_t lo, std::uint32_t hi, ReadFn read, WriteFn write) { ranges_.push_back({lo, hi, std::move(read), std::move(write)}); }

const Bus::Range* Bus::range_of(std::uint32_t physical) const {
    for (auto it = ranges_.rbegin(); it != ranges_.rend(); ++it)
        if (physical >= it->lo && physical <= it->hi) return &*it;
    return nullptr;
}

bool Bus::mapped(std::uint32_t p) const {
    return p < kRdramSize || (p >= kDmem && p < kDmem + kSpSize) || (p >= kRomBase && p <= kRomEnd) || (p >= kPifRam && p < kPifRam + kPifRamSize) ||
           block_of(p) != nullptr || range_of(p) != nullptr;
}

std::uint64_t Bus::read(std::uint32_t p, unsigned size) {
    if (const Range* range = range_of(p)) {
        const std::uint64_t v = range->read ? mask_to(range->read(p, size), size) : 0;
        log_.push_back({BusAccess::Kind::Read, static_cast<std::uint8_t>(size), p, v});
        return v;
    }
    const std::uint8_t* from = nullptr;
    std::size_t room = 0;
    if (p < kRdramSize) {
        from = rdram_.data() + p;
        room = kRdramSize - p;
    } else if (p >= kDmem && p < kDmem + kSpSize) {
        from = sp_.data() + (p - kDmem);
        room = kSpSize - (p - kDmem);
    } else if (p >= kRomBase && p <= kRomEnd) {
        if (p - kRomBase < rom_.size()) {
            from = rom_.data() + (p - kRomBase);
            room = rom_.size() - (p - kRomBase);
        }
    } else if (p >= kPifRam && p < kPifRam + kPifRamSize) {
        from = pif_.data() + (p - kPifRam);
        room = kPifRamSize - (p - kPifRam);
    } else if (block_of(p)) {
        const std::uint64_t v = register_read(p, size);
        log_.push_back({BusAccess::Kind::Read, static_cast<std::uint8_t>(size), p, v});
        return v;
    }
    std::uint64_t v = 0;
    for (unsigned i = 0; i < size; ++i) v = v << 8 | (i < room ? from[i] : 0);
    return v;
}

void Bus::write(std::uint32_t p, unsigned size, std::uint64_t value) {
    if (const Range* range = range_of(p)) {
        const std::uint64_t v = mask_to(value, size);
        log_.push_back({BusAccess::Kind::Write, static_cast<std::uint8_t>(size), p, v});
        if (range->write) range->write(p, size, v);
        return;
    }
    std::uint8_t* to = nullptr;
    std::size_t room = 0;
    if (p < kRdramSize) {
        to = rdram_.data() + p;
        room = kRdramSize - p;
    } else if (p >= kDmem && p < kDmem + kSpSize) {
        to = sp_.data() + (p - kDmem);
        room = kSpSize - (p - kDmem);
    } else if (p >= kPifRam && p < kPifRam + kPifRamSize) {
        to = pif_.data() + (p - kPifRam);
        room = kPifRamSize - (p - kPifRam);
    } else if (block_of(p)) {
        const std::uint64_t v = mask_to(value, size);
        log_.push_back({BusAccess::Kind::Write, static_cast<std::uint8_t>(size), p, v});
        register_write(p, size, v);
        return;
    }
    if (!to) return;   // (the cartridge is read-only)
    std::uint8_t scratch[8];
    write_big(scratch, size, value);
    for (unsigned i = 0; i < size && i < room; ++i) to[i] = scratch[i];
}

std::uint32_t Bus::latched_word(std::uint32_t aligned) const {
    std::uint32_t v = 0;
    for (unsigned i = 0; i < 4; ++i) {
        const auto it = latched_.find(aligned + i);
        v = v << 8 | (it != latched_.end() ? it->second : 0);
    }
    return v;
}

// A register's word: what a program polls for has a value of its own, the rest is what was written.
std::uint64_t Bus::register_read(std::uint32_t p, unsigned size) {
    const auto word = [&](std::uint32_t aligned) -> std::uint32_t {
        if (aligned == kSpStatus) return 1;   // halted
        if (aligned == kViCurrent) return scanline_++ % kViHalfLines;
        return latched_word(aligned);
    };
    std::uint8_t bytes[16] = {};
    const std::uint32_t first = p & ~3u;
    const std::uint32_t last = (p + size - 1) & ~3u;
    for (std::uint32_t a = first, k = 0; a <= last; a += 4, ++k) write_big(bytes + 4 * k, 4, word(a));
    return read_big(bytes + (p - first), size);
}

void Bus::register_write(std::uint32_t p, unsigned size, std::uint64_t value) {
    std::uint8_t bytes[8];
    write_big(bytes, size, value);
    for (unsigned i = 0; i < size; ++i) latched_[p + i] = bytes[i];
    if (p <= kPiWrLen && p + size > kPiWrLen && p >= kPiDramAddr) pi_dma(latched_word(kPiWrLen));   // the PI's cartridge-to-RDRAM DMA
}

void Bus::pi_dma(std::uint32_t length_field) {
    const std::uint32_t dram = latched_word(kPiDramAddr) & 0x00FFFFFF;
    const std::uint32_t cart = latched_word(kPiDramAddr + 4) & 0x1FFFFFFF;
    const std::uint32_t length = (length_field & 0x00FFFFFF) + 1;
    if (cart < kRomBase) return;   // (only the cartridge's ROM is the source of a DMA here)
    const std::uint32_t from = cart - kRomBase;
    for (std::uint32_t i = 0; i < length; ++i) {
        if (dram + i >= kRdramSize) break;
        rdram_[dram + i] = from + i < rom_.size() ? rom_[from + i] : 0;
    }
}

// ---- running a function ------------------------------------------------------------------------------------------------

std::string RunResult::exit() const {
    switch (end) {
        case End::Return: return "return";
        case End::Stopped: return "stopped: " + (fault ? fault->text() : std::string("stopped"));
        case End::Limit: return "limit";
    }
    return "limit";
}

cb::emulate::Run record(const RunResult& result) {
    cb::emulate::Run run;
    run.exit = result.exit();
    const std::pair<const char*, unsigned> names[] = {{"V0", 2},  {"V1", 3},  {"S0", 16}, {"S1", 17}, {"S2", 18}, {"S3", 19}, {"S4", 20},
                                                      {"S5", 21}, {"S6", 22}, {"S7", 23}, {"GP", 28}, {"SP", 29}, {"FP", 30}, {"RA", 31}};
    for (const auto& [name, number] : names) run.results[name] = result.r[number];
    run.results["HI"] = result.hi;
    run.results["LO"] = result.lo;
    for (const unsigned n : {0u, 20u, 22u, 24u, 26u, 28u, 30u}) run.results[std::format("F{}", n)] = result.fpr[n];
    for (const BusAccess& access : result.io) {
        cb::emulate::IoAccess io;
        io.kind = access.text();
        io.port = access.address;
        io.value = access.value;
        io.size = access.size;
        run.io.push_back(std::move(io));
    }
    run.steps = result.steps;
    run.truncated = result.end == End::Limit;
    run.endian = cb::emulate::Endian::Big;
    run.raw = result;
    return run;
}

}  // namespace cb::emulate::r4300
