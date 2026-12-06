// emulate/m68k.cpp -- see m68k.hpp: the bus, the faults' text and the run record (the 68000 itself is the p-code core's, emulate/cpu/pcode_cpu_m68k.cpp).
#include "emulate/m68k.hpp"

#include <algorithm>
#include <format>
#include <utility>

#include "core/error.hpp"

namespace cb::emulate::m68k {

namespace {

constexpr std::uint32_t mask_bytes(unsigned n) { return n >= 4 ? 0xFFFFFFFFu : (1u << (8 * n)) - 1u; }

}  // namespace

// ---- BusAccess, Bus -----------------------------------------------------------------------------------------------

std::string BusAccess::text() const { return std::format("{}{}", kind == Kind::Read ? 'r' : 'w', size); }

Bus::Bus(std::size_t size) : owned_(size, 0), ram_(owned_) {}

Bus::Bus(ByteView image, std::size_t size) : Bus(size) {
    if (image.size() > size) throw UsageError(std::format("an image of {} bytes does not fit a bus of {} bytes", image.size(), size));
    std::copy(image.begin(), image.end(), owned_.begin());
}

Bus Bus::over(ByteSpan ram) {
    Bus bus(std::size_t{0});
    bus.ram_ = ram;
    return bus;
}

void Bus::map(std::uint32_t lo, std::uint32_t hi, ReadFn read, WriteFn write) {
    ranges_.push_back({lo, hi, std::move(read), std::move(write)});
}

std::uint32_t Bus::read(std::uint32_t address, unsigned size) {
    address &= kAddressMask;
    for (const Range& r : ranges_) {
        if (r.lo <= address && address <= r.hi) {
            const std::uint32_t v = r.read ? (r.read(address, size) & mask_bytes(size)) : 0;
            log_.push_back({BusAccess::Kind::Read, static_cast<std::uint8_t>(size), address, v});
            return v;
        }
    }
    if (static_cast<std::uint64_t>(address) + size > ram_.size()) return 0;   // beyond the machine's memory
    std::uint32_t v = 0;
    for (unsigned i = 0; i < size; ++i) v = (v << 8) | ram_[address + i];
    return v;
}

void Bus::write(std::uint32_t address, unsigned size, std::uint32_t value) {
    address &= kAddressMask;
    value &= mask_bytes(size);
    for (const Range& r : ranges_) {
        if (r.lo <= address && address <= r.hi) {
            log_.push_back({BusAccess::Kind::Write, static_cast<std::uint8_t>(size), address, value});
            if (r.write) r.write(address, size, value);
            return;
        }
    }
    if (static_cast<std::uint64_t>(address) + size > ram_.size()) return;
    for (unsigned i = 0; i < size; ++i) ram_[address + i] = static_cast<std::uint8_t>(value >> (8 * (size - 1 - i)));
}

// ---- Fault ---------------------------------------------------------------------------------------------------

std::string Fault::text() const {
    switch (kind) {
        case Kind::NoInstruction: return std::format("no instruction at {:06X}", pc);
        case Kind::NotRun: return "not run: " + mnemonic;
        case Kind::DivideByZero: return "division by zero";
        case Kind::Check: return "CHK exception";
        case Kind::TrapOverflow: return "TRAPV exception";
        case Kind::Trap: return "TRAP";
        case Kind::Illegal: return "ILLEGAL";
        case Kind::Stop: return "STOP";
    }
    return {};
}

std::string RunResult::exit() const {
    switch (end) {
        case End::Return: return "return";
        case End::Stopped: return "stopped: " + (fault ? fault->text() : std::string());
        case End::Limit: break;
    }
    return "limit";
}

cb::emulate::Run record(const RunResult& result) {
    cb::emulate::Run run;
    run.exit = result.exit();
    for (unsigned i = 0; i < 8; ++i) run.results[std::format("D{}", i)] = static_cast<std::uint64_t>(result.d[i]);
    for (unsigned i = 0; i < 8; ++i) run.results[std::format("A{}", i)] = static_cast<std::uint64_t>(result.a[i]);
    run.results["SR"] = static_cast<std::uint64_t>(result.sr);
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

}  // namespace cb::emulate::m68k
