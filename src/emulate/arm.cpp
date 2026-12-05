// cb-unity: alone (file-local names that other files in a batch also use)
#include "emulate/arm.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <format>

#include "core/error.hpp"
#include "decompile/arm_ext.hpp"
#include "core/intmath.hpp"

namespace cb::emulate::arm {

namespace da = decompile::arm;

namespace {

std::uint32_t mask_to(std::uint32_t v, unsigned size) { return size == 4 ? v : v & ((1u << (8 * size)) - 1); }

}  // namespace

std::string BusAccess::text() const { return std::format("{}{}", kind == Kind::Read ? 'r' : 'w', size); }

std::string BiosCall::text() const {
    if (!name.empty()) return std::format("{}({:x},{:x},{:x},{:x})", name, args[0], args[1], args[2], args[3]);
    return std::format("SWI:{:02X}({:X},{:X},{:X},{:X})", function, args[0], args[1], args[2], args[3]); }

std::string Fault::text() const {
    switch (kind) {
        case Kind::NoInstruction: return std::format("no instruction at {:08X}", pc);
        case Kind::NotRun: return "not run: " + mnemonic;
        case Kind::BusError: return std::format("bus error at {:08X}", address);
        case Kind::Swi: return "swi";
    }
    return {};
}

// ---- the bus ---------------------------------------------------------------------------------------------------------

Bus::Bus(System system)
    : system_(system),
      ewram_(system >= System::N3ds ? 0 : system == System::Gba ? kEwramSize : kNdsMainSize, 0),
      iwram_(system >= System::N3ds ? 0 : system == System::Gba ? kIwramSize : kNdsSharedSize, 0),
      io_(system >= System::N3ds ? 0 : system == System::Gba ? kIoSize : kNdsIoSize, 0),
      palette_(system >= System::N3ds ? 0 : system == System::Gba ? kPaletteSize : 0x800, 0),
      vram_(system >= System::N3ds ? 0 : system == System::Gba ? kVramSize : kNdsVramSize, 0),
      oam_(system >= System::N3ds ? 0 : system == System::Gba ? kOamSize : 0x800, 0),
      sram_(system >= System::N3ds ? 0 : system == System::Gba ? kSramSize : 0, 0xFF) {
    if (system == System::Nds9) {
        itcm_.assign(kNdsItcmSize, 0);
        dtcm_.assign(kNdsDtcmSize, 0);
    } else if (system == System::Nds7) {
        wram7_.assign(kNdsWram7Size, 0);
    }
}

void Bus::load(std::uint32_t address, ByteView data) {
    if (paged()) {
        for (std::size_t i = 0; i < data.size(); ++i) paged_.write(address + static_cast<std::uint32_t>(i), 1, data[i]);
        return;
    }
    for (std::size_t i = 0; i < data.size(); ++i) {
        std::size_t room = 0;
        if (std::uint8_t* to = place(address + static_cast<std::uint32_t>(i), room)) *to = data[i];
    }
}

std::uint32_t Bus::cp15_read(std::uint32_t reg) {
    const auto it = cp15_.find(reg);
    if (it != cp15_.end()) return it->second;
    switch (reg >> 4) {
        case 0x000: return (reg & 15) == 0 ? 0x41059461u : 0x0F0D2112u;   // the ARM946E-S's ID code (opcode 2: 0) and cache type (1)
        case 0x10: return 0x00052078u;                                     // the control register as the boot code leaves it
        default: return 0;
    }
}

void Bus::cp15_write(std::uint32_t reg, std::uint32_t value) {
    cp15_[reg] = value;
    if (reg == 0x910) {   // c9, c1, opcode 2 = 0: the data TCM region
        dtcm_base_ = value & 0xFFFFF000u;
        dtcm_size_ = (value >> 1 & 0x1F) >= 3 && (value >> 1 & 0x1F) <= 23 ? 512u << (value >> 1 & 0x1F) : 0;
        if (dtcm_size_ > kNdsDtcmSize) dtcm_size_ = kNdsDtcmSize;
    }
}

void Bus::map(std::uint32_t lo, std::uint32_t hi, ReadFn read, WriteFn write) { ranges_.push_back({lo, hi, std::move(read), std::move(write)}); }

const Bus::Range* Bus::range_of(std::uint32_t address) const {
    for (auto it = ranges_.rbegin(); it != ranges_.rend(); ++it)
        if (address >= it->lo && address <= it->hi) return &*it;
    return nullptr;
}

std::uint8_t* Bus::place(std::uint32_t a, std::size_t& room) {
    const auto at = [&](Bytes& memory, std::uint32_t offset) {
        room = memory.size() - offset;
        return memory.data() + offset;
    };
    if (paged()) return nullptr;
    if (system_ != System::Gba) {
        if (system_ == System::Nds9) {
            if (a - dtcm_base_ < dtcm_size_) return at(dtcm_, (a - dtcm_base_) & (kNdsDtcmSize - 1));   // (over the main RAM it lies in)
            if (a < 0x02000000) return at(itcm_, a & (kNdsItcmSize - 1));
        }
        switch (a >> 24) {
            case 0x02: return at(ewram_, a & (kNdsMainSize - 1));
            case 0x03:
                if (system_ == System::Nds7 && a >= kNdsWram7Base) return at(wram7_, a & (kNdsWram7Size - 1));
                return at(iwram_, a & (kNdsSharedSize - 1));
            case 0x04: return (a & 0xFFFFFF) < io_.size() ? at(io_, a & 0xFFFFFF) : nullptr;
            case 0x05: return system_ == System::Nds9 ? at(palette_, a & 0x7FF) : nullptr;
            case 0x06: {
                if (system_ != System::Nds9) return nullptr;
                const std::uint32_t within = a & 0x1FFFFF;
                switch ((a >> 21) & 7) {   // engine A background, B background, A objects, B objects, the LCDC window
                    case 0: return within < 0x80000 ? at(vram_, within) : nullptr;
                    case 1: return within < 0x20000 ? at(vram_, 0x80000 + within) : nullptr;
                    case 2: return within < 0x40000 ? at(vram_, 0xA0000 + within) : nullptr;
                    case 3: return within < 0x20000 ? at(vram_, 0xE0000 + within) : nullptr;
                    case 4: return within < 0xA4000 ? at(vram_, 0x100000 + within) : nullptr;
                    default: return nullptr;
                }
            }
            case 0x07: return system_ == System::Nds9 ? at(oam_, a & 0x7FF) : nullptr;
            default: return nullptr;
        }
    }
    switch (a >> 24) {
        case 0x02: return at(ewram_, a & (kEwramSize - 1));
        case 0x03: return at(iwram_, a & (kIwramSize - 1));
        case 0x04: return (a & 0xFFFFFF) < kIoSize ? at(io_, a & 0xFFFFFF) : nullptr;
        case 0x05: return at(palette_, a & (kPaletteSize - 1));
        case 0x06: {
            std::uint32_t off = a & 0x1FFFF;
            if (off >= kVramSize) off -= 0x8000;   // (the last 32 KB of the 128 KB window repeat the object tiles)
            return at(vram_, off);
        }
        case 0x07: return at(oam_, a & (kOamSize - 1));
        case 0x0E: case 0x0F: return at(sram_, a & (kSramSize - 1));
        default: return nullptr;
    }
}

bool Bus::copy_block(std::uint32_t address, std::uint8_t* out, std::size_t size) {
    if (!paged()) return false;
    for (const Range& range : ranges_)
        if (address <= range.hi && address + size - 1 >= range.lo) return false;
    if (!mapped(address) || !mapped(address + static_cast<std::uint32_t>(size) - 1)) return false;
    paged_.read_block(address, out, size);
    return true;
}

const std::uint8_t* Bus::plain_block(std::uint32_t address, std::size_t size) {
    if (paged()) return nullptr;   // (a big-endian bus gives its words reversed, as it holds them)
    for (const Range& range : ranges_)
        if (address <= range.hi && address + size - 1 >= range.lo) return nullptr;
    const std::uint32_t region = address >> 24;
    if (system_ != System::Gba) {   // the DS: its memories (not the registers, whose reads are logged)
        if (region == 0x04) return nullptr;
        std::size_t room = 0;
        const std::uint8_t* from = place(address, room);
        return from && size <= room ? from : nullptr;
    }
    if (region >= 0x08 && region <= 0x0D) {
        const std::size_t offset = address & 0x1FFFFFF;
        return offset + size <= rom_.size() ? rom_.data() + offset : nullptr;
    }
    if (region != 0x02 && region != 0x03) return nullptr;
    std::size_t room = 0;
    const std::uint8_t* from = place(address, room);
    return from && size <= room ? from : nullptr;
}

bool Bus::mapped(std::uint32_t address) const {
    if (range_of(address)) return true;
    if (paged()) return system_ == System::N3ds ? address >= 0x00100000 && address < 0x20000000 : address >= 0x81000000;
    if (system_ != System::Gba) {
        std::size_t room = 0;
        return const_cast<Bus*>(this)->place(address, room) != nullptr;   // (place only finds where; it changes nothing)
    }
    switch (address >> 24) {
        case 0x00: return address < kBiosSize;
        case 0x02: case 0x03: case 0x05: case 0x06: case 0x07: case 0x08: case 0x09: case 0x0A: case 0x0B: case 0x0C: case 0x0D: case 0x0E: case 0x0F: return true;
        case 0x04: return (address & 0xFFFFFF) < kIoSize;
        default: return false;
    }
}

std::uint32_t Bus::read(std::uint32_t address, unsigned size) {
    const std::uint32_t region = address >> 24;
    if (const Range* range = range_of(address)) {
        const std::uint32_t v = range->read ? mask_to(range->read(address, size), size) : 0;
        log_.push_back({BusAccess::Kind::Read, static_cast<std::uint8_t>(size), address, v});
        return v;
    }
    std::uint32_t v = 0;
    if (system_ == System::Gba && region >= 0x08 && region <= 0x0D) {
        const std::size_t offset = address & 0x1FFFFFF;
        for (unsigned i = 0; i < size; ++i) {
            const std::size_t at = offset + i;
            const std::uint32_t byte = at < rom_.size() ? rom_[at] : ((((address + i) >> 1) & 0xFFFF) >> (8 * ((address + i) & 1))) & 0xFF;   // (past the image: the address bus's value)
            v |= byte << (8 * i);
        }
        return v;
    }
    if (paged()) return static_cast<std::uint32_t>(paged_.read(address, size));
    std::size_t room = 0;
    if (big_endian_ && size < 4) address ^= 4 - size;   // (a byte is at address ^ 3 of the reversed word, a halfword at address ^ 2)
    const std::uint8_t* from = place(address, room);
    for (unsigned i = 0; from && i < size && i < room; ++i) v |= static_cast<std::uint32_t>(from[i]) << (8 * i);
    if (region == 0x04 && from) log_.push_back({BusAccess::Kind::Read, static_cast<std::uint8_t>(size), address, v});
    return v;
}

void Bus::write(std::uint32_t address, unsigned size, std::uint32_t value) {
    const std::uint32_t region = address >> 24;
    if (const Range* range = range_of(address)) {
        const std::uint32_t v = mask_to(value, size);
        log_.push_back({BusAccess::Kind::Write, static_cast<std::uint8_t>(size), address, v});
        if (range->write) range->write(address, size, v);
        return;
    }
    if (system_ == System::Gba && region >= 0x08 && region <= 0x0D) return;   // the cartridge's ROM
    if (system_ == System::Nds9 && size == 1 && (region == 0x05 || region == 0x07 || (region == 0x06 && (address >> 21 & 7) != 4))) return;   // (8-bit writes to video memory are dropped)
    if (system_ == System::Gba && size == 1 && (region == 0x05 || region == 0x06 || region == 0x07)) {   // a byte written to video memory
        if (region == 0x07 || (region == 0x06 && (address & 0x1FFFF) >= 0x10000)) return;   // (object memory ignores it)
        value = (value & 0xFF) * 0x0101;
        address &= ~1u;
        size = 2;
    }
    if (paged()) {
        paged_.write(address, size, value);
        return;
    }
    std::size_t room = 0;
    if (big_endian_ && size < 4) address ^= 4 - size;
    std::uint8_t* to = place(address, room);
    for (unsigned i = 0; to && i < size && i < room; ++i) to[i] = static_cast<std::uint8_t>(value >> (8 * i));
    if (region == 0x04 && to) log_.push_back({BusAccess::Kind::Write, static_cast<std::uint8_t>(size), address, mask_to(value, size)});
}

// ---- the run result --------------------------------------------------------------------------------------------------

std::string RunResult::exit() const {
    switch (end) {
        case End::Return: return "return";
        case End::Stopped: return "stopped: " + (fault ? fault->text() : std::string("stopped"));
        case End::Limit: return "limit";
    }
    return "limit";
}

// The BIOS calls that are arithmetic or memory moves, as the BIOS does them; the others return 0.
void bios_answer(Bus& bus, std::array<std::uint32_t, 4>& r, std::uint32_t function) {
    const bool ds = bus.system() != System::Gba;   // (the DS numbers the calls differently: Div is 9, Sqrt 13)
    const auto divide = [&](std::int32_t number, std::int32_t divisor) {
        if (divisor == 0) {
            r[0] = 0;
            r[1] = static_cast<std::uint32_t>(number);
            r[3] = 0;
            return;
        }
        const std::int64_t q = static_cast<std::int64_t>(number) / divisor, rem = static_cast<std::int64_t>(number) % divisor;
        r[0] = static_cast<std::uint32_t>(q);
        r[1] = static_cast<std::uint32_t>(rem);
        r[3] = static_cast<std::uint32_t>(q < 0 ? -q : q);
    };
    switch (function) {
        case 0x06: if (ds) break; divide(static_cast<std::int32_t>(r[0]), static_cast<std::int32_t>(r[1])); return;
        case 0x09: if (!ds) break; divide(static_cast<std::int32_t>(r[0]), static_cast<std::int32_t>(r[1])); return;
        case 0x07: if (ds) break; divide(static_cast<std::int32_t>(r[1]), static_cast<std::int32_t>(r[0])); return;
        case 0x08: case 0x0D: {
            if ((function == 0x08) == ds) break;
            std::uint32_t root = static_cast<std::uint32_t>(std::sqrt(static_cast<double>(r[0])));
            while (static_cast<std::uint64_t>(root) * root > r[0]) --root;
            while (static_cast<std::uint64_t>(root + 1) * (root + 1) <= r[0]) ++root;
            r[0] = root;
            return;
        }
        case 0x0B: case 0x0C: {
            const bool fill = (r[2] >> 24) & 1;
            const bool words = function == 0x0C || ((r[2] >> 26) & 1);
            std::uint32_t count = r[2] & 0x1FFFFF;
            if (function == 0x0C) count = (count + 7) & ~7u;
            const unsigned size = words ? 4 : 2;
            std::uint32_t from = r[0] & ~(size - 1), to = r[1] & ~(size - 1);
            const std::uint32_t pattern = bus.mapped(from) ? bus.read(from, size) : 0;
            for (std::uint32_t k = 0; k < count; ++k) {
                if (bus.mapped(to)) bus.write(to, size, fill ? pattern : (bus.mapped(from) ? bus.read(from, size) : 0));
                to += size;
                if (!fill) from += size;
            }
            return;
        }
        default: break;
    }
    r[0] = 0;   // (every other call returns 0 and changes nothing else)
}

cb::emulate::Run record(const RunResult& result) {
    cb::emulate::Run run;
    run.exit = result.exit();
    const std::pair<const char*, unsigned> names[] = {{"R0", 0},  {"R1", 1},  {"R4", 4},  {"R5", 5},  {"R6", 6},  {"R7", 7},
                                                      {"R8", 8},  {"R9", 9},  {"R10", 10}, {"R11", 11}, {"SP", 13}};
    for (const auto& [name, number] : names) run.results[name] = static_cast<std::uint64_t>(result.r[number]);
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
        c.name = call.name.empty() ? std::format("SWI:{:02X}", call.function) : call.name;
        c.args = std::vector<std::int64_t>(call.args.begin(), call.args.end());
        run.calls.push_back(std::move(c));
    }
    run.steps = result.steps;
    run.truncated = result.end == End::Limit;
    run.endian = cb::emulate::Endian::Little;
    run.raw = result;
    return run;
}

}  // namespace cb::emulate::arm
