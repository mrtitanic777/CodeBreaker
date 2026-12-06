// emulate/sh2.cpp -- the SH-2's and SH-4's bus (sh2.hpp): memory, devices, the on-chip registers and the log. The processor is the p-code core's (emulate/cpu/pcode_cpu_sh.cpp).

#include "emulate/sh2.hpp"

#include <algorithm>
#include <cstring>
#include <format>
#include <limits>

#include "core/error.hpp"
#include "decompile/sh2.hpp"

namespace cb::emulate::sh2 {

namespace {

// The divide unit's registers, as offsets from $FFFFFE00.
constexpr std::uint32_t kDvsr = 0x100, kDvdnt = 0x104, kDvcr = 0x108, kDvdnth = 0x110, kDvdntl = 0x114;
constexpr std::uint32_t kChipBytes = 0x200;

std::uint32_t chip_offset(std::uint32_t address) {
    const std::uint32_t off = address - kChipBase;
    return off >= 0x120 && off < 0x140 ? off - 0x20 : off;   // (the divide unit's registers are seen twice)
}

std::int32_t as_signed(std::uint32_t v) { return static_cast<std::int32_t>(v); }

}  // namespace

std::string BusAccess::text() const {
    if (kind == Kind::Call) return "call";
    if (kind == Kind::Cache) return "cache";
    return std::format("{}{}", kind == Kind::Read ? 'r' : 'w', static_cast<unsigned>(size));
}

// ---- the bus ----------------------------------------------------------------------------------------------------

Bus::Bus() : chip_(kChipBytes, 0) {}
Bus::Bus(Variant variant) : variant_(variant), chip_(kChipBytes, 0) {}

void Bus::on_enter(std::uint32_t lo, std::uint32_t hi, EnterFn entered) { enter_.push_back({lo & kPhysicalMask, hi & kPhysicalMask, std::move(entered)}); }

void Bus::enter(std::uint32_t pc, const std::array<std::uint32_t, 16>& regs) const {
    const std::uint32_t physical = pc & kPhysicalMask;
    for (const Enter& e : enter_)
        if (physical >= e.lo && physical <= e.hi) e.fn(pc, regs);
}

void Bus::note(BusAccess::Kind kind, std::uint32_t address, std::uint32_t value) { log_.push_back({kind, 4, address, value}); }

void Bus::add_ram(std::uint32_t lo, std::size_t size) {
    lo &= kPhysicalMask;
    for (const Region& r : regions_)
        if (lo < r.lo + r.data.size() && r.lo < lo + size) throw UsageError(std::format("RAM at {:08x} overlaps the region at {:08x}", lo, r.lo));
    regions_.push_back({lo, Bytes(size, 0)});
}

const Bus::Region* Bus::region_of(std::uint32_t physical) const {
    for (const Region& r : regions_)
        if (physical >= r.lo && physical - r.lo < r.data.size()) return &r;
    return nullptr;
}
Bus::Region* Bus::region_of(std::uint32_t physical) { return const_cast<Region*>(static_cast<const Bus*>(this)->region_of(physical)); }

const Bus::Range* Bus::range_of(std::uint32_t physical) const {
    for (const Range& r : ranges_)
        if (physical >= r.lo && physical <= r.hi) return &r;
    return nullptr;
}

void Bus::load(std::uint32_t address, ByteView data) {
    const std::uint32_t physical = address & kPhysicalMask;
    Region* r = region_of(physical);
    if (!r || physical - r->lo + data.size() > r->data.size()) throw UsageError(std::format("no RAM holds {} bytes at {:08x}", data.size(), address));
    std::copy(data.begin(), data.end(), r->data.begin() + (physical - r->lo));
}

void Bus::map(std::uint32_t lo, std::uint32_t hi, ReadFn read, WriteFn write) {
    ranges_.push_back({lo & kPhysicalMask, hi & kPhysicalMask, std::move(read), std::move(write)});
}

bool Bus::mapped(std::uint32_t address) const {
    if (is_chip(address)) return true;
    const std::uint32_t physical = address & kPhysicalMask;
    return range_of(physical) != nullptr || region_of(physical) != nullptr;
}

bool Bus::is_ram(std::uint32_t address) const {
    return !is_chip(address) && range_of(address & kPhysicalMask) == nullptr && region_of(address & kPhysicalMask) != nullptr;
}

ByteSpan Bus::region(std::uint32_t address) {
    Region* r = region_of(address & kPhysicalMask);
    return r ? ByteSpan(r->data) : ByteSpan();
}
ByteView Bus::region(std::uint32_t address) const {
    const Region* r = region_of(address & kPhysicalMask);
    return r ? ByteView(r->data) : ByteView();
}
std::uint32_t Bus::region_base(std::uint32_t address) const {
    const Region* r = region_of(address & kPhysicalMask);
    return r ? r->lo : 0;
}

std::uint32_t Bus::peek(std::uint32_t address, unsigned size) const {
    const std::uint32_t physical = address & kPhysicalMask;
    const Region* r = region_of(physical);
    if (!r || physical - r->lo + size > r->data.size()) return 0;
    std::uint32_t v = 0;
    for (unsigned i = 0; i < size; ++i) {   // (the SH-4 is little-endian: the byte at the lowest address is the lowest)
        const unsigned k = little_endian() ? size - 1 - i : i;
        v = v << 8 | r->data[physical - r->lo + k];
    }
    return v;
}

std::uint32_t Bus::chip_word(std::uint32_t offset) const {
    return static_cast<std::uint32_t>(chip_[offset]) << 24 | static_cast<std::uint32_t>(chip_[offset + 1]) << 16 |
           static_cast<std::uint32_t>(chip_[offset + 2]) << 8 | chip_[offset + 3];
}
void Bus::set_chip_word(std::uint32_t offset, std::uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) chip_[offset + i] = static_cast<std::uint8_t>(value >> (24 - 8 * i));
}

std::uint32_t Bus::chip_read(std::uint32_t offset, unsigned size) const {
    std::uint32_t v = 0;
    for (unsigned i = 0; i < size && offset + i < chip_.size(); ++i) v = v << 8 | chip_[offset + i];
    return v;
}

// 32-bit / 32-bit: DVDNT written. The quotient is in DVDNT and DVDNTL, the remainder in DVDNTH; a divisor of zero (or the one quotient that
// does not fit) sets OVF and gives the largest value of the dividend's sign.
void Bus::divide32() {
    const std::int32_t dividend = as_signed(chip_word(kDvdnt));
    const std::int32_t divisor = as_signed(chip_word(kDvsr));
    std::uint32_t quotient, remainder;
    if (divisor == 0 || (dividend == std::numeric_limits<std::int32_t>::min() && divisor == -1)) {
        set_chip_word(kDvcr, chip_word(kDvcr) | 1);
        quotient = dividend < 0 ? 0x80000000u : 0x7FFFFFFFu;
        remainder = divisor == 0 ? static_cast<std::uint32_t>(dividend) : 0;
    } else {
        quotient = static_cast<std::uint32_t>(dividend / divisor);
        remainder = static_cast<std::uint32_t>(dividend % divisor);
    }
    set_chip_word(kDvdnt, quotient);
    set_chip_word(kDvdntl, quotient);
    set_chip_word(kDvdnth, remainder);
}

// 64-bit / 32-bit: DVDNTL written (DVDNTH holds the high half).
void Bus::divide64() {
    const std::int64_t dividend = static_cast<std::int64_t>(static_cast<std::uint64_t>(chip_word(kDvdnth)) << 32 | chip_word(kDvdntl));
    const std::int32_t divisor = as_signed(chip_word(kDvsr));
    std::uint32_t quotient, remainder;
    bool overflow = divisor == 0 || (dividend == std::numeric_limits<std::int64_t>::min() && divisor == -1);
    std::int64_t q = 0, r = 0;
    if (!overflow) {
        q = dividend / divisor;
        r = dividend % divisor;
        overflow = q > std::numeric_limits<std::int32_t>::max() || q < std::numeric_limits<std::int32_t>::min();
    }
    if (overflow) {
        set_chip_word(kDvcr, chip_word(kDvcr) | 1);
        quotient = dividend < 0 ? 0x80000000u : 0x7FFFFFFFu;
        remainder = divisor == 0 ? static_cast<std::uint32_t>(dividend) : static_cast<std::uint32_t>(r);
    } else {
        quotient = static_cast<std::uint32_t>(q);
        remainder = static_cast<std::uint32_t>(r);
    }
    set_chip_word(kDvdnt, quotient);
    set_chip_word(kDvdntl, quotient);
    set_chip_word(kDvdnth, remainder);
}

void Bus::chip_write(std::uint32_t offset, unsigned size, std::uint32_t value) {
    for (unsigned i = 0; i < size && offset + i < chip_.size(); ++i) chip_[offset + i] = static_cast<std::uint8_t>(value >> (8 * (size - 1 - i)));
    if (size != 4) return;
    if (offset == kDvdnt) divide32();
    else if (offset == kDvdntl) divide64();
}

std::uint32_t Bus::read(std::uint32_t address, unsigned size) {
    std::uint32_t value = 0;
    std::uint32_t logged = address & kPhysicalMask;
    if (variant_ == Variant::Sh4 && address >= kP4Base) {
        value = p4_read(address, size);
        log_.push_back({BusAccess::Kind::Read, static_cast<std::uint8_t>(size), address, value});
        return value;
    }
    if (address >= kChipBase && variant_ == Variant::Sh2) {
        logged = address;
        value = chip_read(chip_offset(address), size);
    } else if (const Range* range = range_of(address & kPhysicalMask)) {
        value = range->read ? range->read(address & kPhysicalMask, size) : 0;
        if (size < 4) value &= (1u << (8 * size)) - 1;
    } else {
        return peek(address, size);
    }
    log_.push_back({BusAccess::Kind::Read, static_cast<std::uint8_t>(size), logged, value});
    return value;
}

void Bus::write(std::uint32_t address, unsigned size, std::uint32_t value) {
    if (size < 4) value &= (1u << (8 * size)) - 1;
    if (variant_ == Variant::Sh4 && address >= kP4Base) {
        if (address >= 0xE0000000u && address < 0xE4000000u) {   // the store queues: written as memory, copied out by PREF
            if (size == 4) store_queue_[(address >> 2) & 15] = value;
            return;
        }
        log_.push_back({BusAccess::Kind::Write, static_cast<std::uint8_t>(size), address, value});
        p4_write(address, size, value);
        return;
    }
    if (address >= kChipBase && variant_ == Variant::Sh2) {
        log_.push_back({BusAccess::Kind::Write, static_cast<std::uint8_t>(size), address, value});
        chip_write(chip_offset(address), size, value);
        return;
    }
    const std::uint32_t physical = address & kPhysicalMask;
    if (const Range* range = range_of(physical)) {
        log_.push_back({BusAccess::Kind::Write, static_cast<std::uint8_t>(size), physical, value});
        if (range->write) range->write(physical, size, value);
        return;
    }
    Region* r = region_of(physical);
    if (!r || physical - r->lo + size > r->data.size()) return;
    for (unsigned i = 0; i < size; ++i) {
        const unsigned shift = little_endian() ? 8 * i : 8 * (size - 1 - i);
        r->data[physical - r->lo + i] = static_cast<std::uint8_t>(value >> shift);
    }
}

// ---- the SH-4's P4 area ------------------------------------------------------------------------------------------------

std::uint32_t Bus::p4_read(std::uint32_t address, unsigned size) {
    if (address >= 0xE0000000u && address < 0xE4000000u) return size == 4 ? store_queue_[(address >> 2) & 15] : 0;
    std::uint32_t v = 0;
    for (unsigned i = 0; i < size; ++i) {   // (little-endian)
        const auto it = p4_.find(address + (size - 1 - i));
        v = v << 8 | (it == p4_.end() ? 0u : it->second);
    }
    return v;
}

void Bus::p4_write(std::uint32_t address, unsigned size, std::uint32_t value) {
    for (unsigned i = 0; i < size; ++i) p4_[address + i] = static_cast<std::uint8_t>(value >> (8 * i));
}

// A PREF of a store queue address: the 32 bytes of the queue go to external memory at the address QACR0 or QACR1 and the address's low bits give.
void Bus::flush_store_queue(std::uint32_t address) {
    const unsigned queue = (address >> 5) & 1;
    const std::uint32_t qacr = p4_read(queue == 0 ? 0xFF000038u : 0xFF00003Cu, 4);
    const std::uint32_t target = ((qacr & 0x1C) << 24) | (address & 0x03FFFFE0u);
    for (unsigned k = 0; k < 8; ++k) write(target + 4 * k, 4, store_queue_[queue * 8 + k]);
}

// ---- faults ------------------------------------------------------------------------------------------------------

std::string Fault::text() const {
    switch (kind) {
        case Kind::NoInstruction: return std::format("no instruction at {:08x}", pc);
        case Kind::AddressError: return std::format("address error at {:08x}", address);
        case Kind::BusError: return std::format("bus error at {:08x}", address);
        case Kind::IllegalSlot: return std::format("illegal slot at {:08x}", pc);
        case Kind::Trap: return std::format("trapa {}", code);
        case Kind::Sleep: return "sleep";
        case Kind::FpuDisabled: return std::format("fpu disabled at {:08x}", pc);
    }
    return "fault";
}

std::string RunResult::exit() const {
    switch (end) {
        case End::Return: return "return";
        case End::Stopped: return "stopped: " + (fault ? fault->text() : std::string("stopped"));
        case End::Limit: return "limit";
    }
    return "limit";
}

}  // namespace cb::emulate::sh2
