#include "emulate/mips.hpp"

#include <algorithm>
#include <bit>
#include <format>

#include "core/error.hpp"

namespace cb::emulate::mips {

namespace {

constexpr std::uint32_t kBiosBase = 0x1FC00000;
constexpr std::size_t kBiosSize = 0x80000;
constexpr std::uint32_t kRamWindow = 0x800000;   // the 2 MB is seen four times

std::uint32_t physical(std::uint32_t address) { return address >= 0xC0000000u ? address : address & 0x1FFFFFFFu; }

std::uint32_t mask_to(std::uint32_t v, unsigned size) { return size == 4 ? v : v & ((1u << (8 * size)) - 1); }

}  // namespace

std::string BusAccess::text() const { return std::format("{}{}", kind == Kind::Read ? 'r' : 'w', size); }

std::string BiosCall::text() const {
    return std::format("{:X}:{:X}({:X},{:X},{:X},{:X})", table, function, args[0], args[1], args[2], args[3]);
}

std::string Fault::text() const {
    switch (kind) {
        case Kind::NoInstruction: return std::format("no instruction at {:08X}", pc);
        case Kind::NotRun: return "not run: " + mnemonic;
        case Kind::AddressError: return std::format("address error at {:08X}", address);
        case Kind::BusError: return std::format("bus error at {:08X}", address);
        case Kind::Overflow: return "arithmetic overflow";
        case Kind::Break: return std::format("break {}", code);
        case Kind::Syscall: return "syscall";
    }
    return {};
}

// ---- the bus ---------------------------------------------------------------------------------------------------------

Bus::Bus() : ram_(kRamSize, 0), scratch_(kScratchSize, 0) {
    map(kDeviceLow, kDeviceHigh);
    map(0xFFFE0000u, 0xFFFE01FFu);   // the cache control register
}

Bus::Bus(ByteView ram) : Bus() {
    if (ram.size() > kRamSize) throw UsageError("a RAM image is at most 2 MB");
    std::copy(ram.begin(), ram.end(), ram_.begin());
}

void Bus::map(std::uint32_t lo, std::uint32_t hi, ReadFn read, WriteFn write) {
    ranges_.push_back({lo, hi, std::move(read), std::move(write)});
}

void Bus::set_bios(ByteView image) {
    bios_.assign(image.begin(), image.begin() + static_cast<std::ptrdiff_t>(std::min(image.size(), kBiosSize)));
}

const Bus::Range* Bus::range_of(std::uint32_t phys) const {
    for (auto it = ranges_.rbegin(); it != ranges_.rend(); ++it)
        if (phys >= it->lo && phys <= it->hi) return &*it;
    return nullptr;
}

bool Bus::mapped(std::uint32_t address) const {
    const std::uint32_t p = physical(address);
    return p < kRamWindow || (p >= kScratchBase && p < kScratchBase + kScratchSize) || (p >= kBiosBase && p < kBiosBase + kBiosSize) ||
           range_of(p) != nullptr;
}

std::uint32_t Bus::read(std::uint32_t address, unsigned size) {
    const std::uint32_t p = physical(address);
    if (const Range* range = range_of(p)) {
        const std::uint32_t v = range->read ? mask_to(range->read(p, size), size) : 0;
        log_.push_back({BusAccess::Kind::Read, static_cast<std::uint8_t>(size), p, v});
        return v;
    }
    const std::uint8_t* from = nullptr;
    std::size_t room = 0;
    if (p < kRamWindow) {
        from = ram_.data() + (p & (kRamSize - 1));
        room = kRamSize - (p & (kRamSize - 1));
    } else if (p >= kScratchBase && p < kScratchBase + kScratchSize) {
        from = scratch_.data() + (p - kScratchBase);
        room = kScratchSize - (p - kScratchBase);
    } else if (p >= kBiosBase && p < kBiosBase + kBiosSize && p - kBiosBase < bios_.size()) {
        from = bios_.data() + (p - kBiosBase);
        room = bios_.size() - (p - kBiosBase);
    }
    std::uint32_t v = 0;
    for (unsigned i = 0; i < size && i < room; ++i) v |= static_cast<std::uint32_t>(from[i]) << (8 * i);
    return v;
}

void Bus::write(std::uint32_t address, unsigned size, std::uint32_t value) {
    const std::uint32_t p = physical(address);
    if (const Range* range = range_of(p)) {
        const std::uint32_t v = mask_to(value, size);
        log_.push_back({BusAccess::Kind::Write, static_cast<std::uint8_t>(size), p, v});
        if (range->write) range->write(p, size, v);
        return;
    }
    std::uint8_t* to = nullptr;
    std::size_t room = 0;
    if (p < kRamWindow) {
        to = ram_.data() + (p & (kRamSize - 1));
        room = kRamSize - (p & (kRamSize - 1));
    } else if (p >= kScratchBase && p < kScratchBase + kScratchSize) {
        to = scratch_.data() + (p - kScratchBase);
        room = kScratchSize - (p - kScratchBase);
    }
    for (unsigned i = 0; i < size && i < room; ++i) to[i] = static_cast<std::uint8_t>(value >> (8 * i));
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
    for (const auto& [name, number] : names) run.results[name] = static_cast<std::uint64_t>(result.r[number]);
    run.results["HI"] = static_cast<std::uint64_t>(result.hi);
    run.results["LO"] = static_cast<std::uint64_t>(result.lo);
    for (const BusAccess& access : result.io) {
        cb::emulate::IoAccess io;
        io.kind = access.text();
        io.port = access.address;
        io.value = access.value;
        io.size = access.size;
        run.io.push_back(std::move(io));
    }
    for (const BiosCall& call : result.bios) {
        cb::emulate::Call c;
        c.name = std::format("{:X}:{:X}", call.table, call.function);
        c.args = std::vector<std::int64_t>(call.args.begin(), call.args.end());
        run.calls.push_back(std::move(c));
    }
    run.steps = result.steps;
    run.truncated = result.end == End::Limit;
    run.endian = cb::emulate::Endian::Little;
    run.raw = result;
    return run;
}

}  // namespace cb::emulate::mips
