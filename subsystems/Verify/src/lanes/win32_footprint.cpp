// cb-unity: alone
// verify/lanes/win32_footprint.cpp -- what of the original program a function's runs can depend on (see win32_internal.hpp).
//
// The code sections are cut where functions start and end. A piece leads to another when its bytes hold the other's address: as an operand or an
// entry of a table (any four bytes), or as the target of a call or a jump (E8, E9, 0F 8x at any place). What a function leads to, over any number
// of pieces, is its footprint. That is more than its runs use, but it is worked out from the bytes alone, so it is a guess all the same: a run
// can compute an address. Every run is therefore checked against it (Footprints::holds), and one that left it counts for this program only.

#include <algorithm>
#include <format>

#include "core/crypto.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "verify/lanes/win32_internal.hpp"

namespace cb::verify::lanes {

namespace emu = emulate::emulator;

namespace {

constexpr int kFootprintRev = 1;
constexpr std::uint32_t kTail = 16;   // an instruction that begins in a piece ends within this of its end

std::uint32_t dword_at(ByteView b, std::size_t i) {
    return static_cast<std::uint32_t>(b[i]) | static_cast<std::uint32_t>(b[i + 1]) << 8 | static_cast<std::uint32_t>(b[i + 2]) << 16 | static_cast<std::uint32_t>(b[i + 3]) << 24;
}

}  // namespace

Win32Footprints::Win32Footprints(std::shared_ptr<const emu::LoadedModule> module, const std::string& surroundings, ImportArgc argc)
    : module_(std::move(module)), argc_(std::move(argc)) {
    const emu::LoadedModule& m = *module_;
    lo_ = m.va0;
    hi_ = m.va0 + m.code.size();
    std::set<std::uint32_t> cuts;
    for (const emu::CodeRange& r : m.ranges) {
        cuts.insert(r.lo);
        cuts.insert(r.hi);
    }
    for (const auto& [start, end] : m.functions) {
        cuts.insert(m.va0 + start);
        cuts.insert(m.va0 + end);
    }
    cuts.insert(static_cast<std::uint32_t>(lo_));
    for (const std::uint32_t at : cuts)
        if (at < hi_) starts_.push_back(at);
    pieces_.resize(starts_.size());
    // what every run of the program is given, whatever the function
    std::string shape = std::format("footprint {} {:x} {:x}", kFootprintRev, lo_, hi_);
    for (const emu::CodeRange& r : m.ranges) shape += std::format(" {:x}-{:x}", r.lo, r.hi);
    for (const auto& [slot, name] : m.imports) shape += std::format(" {:x}={}!{}", slot, name.dll, name.name);
    shape_ = shape + "|" + surroundings;
}

std::size_t Win32Footprints::piece_of(std::uint64_t va) const {
    return static_cast<std::size_t>(std::upper_bound(starts_.begin(), starts_.end(), va) - starts_.begin()) - 1;
}

const Win32Footprints::Piece& Win32Footprints::piece(std::size_t index) const {
    Piece& p = pieces_[index];
    if (!p.digest.empty()) return p;
    const emu::LoadedModule& m = *module_;
    const std::uint32_t lo = starts_[index], hi = index + 1 < starts_.size() ? starts_[index + 1] : static_cast<std::uint32_t>(hi_);
    const std::size_t at = lo - m.va0, size = hi - lo;
    const ByteView with_tail = ByteView(m.code).subspan(at, std::min<std::size_t>(size + kTail, m.code.size() - at));
    std::string imports;
    std::set<std::size_t> leads;
    const auto to = [&](std::uint32_t va) {
        if (lo_ <= va && va < hi_) leads.insert(piece_of(va));
    };
    for (std::size_t i = 0; i < size && i + 4 <= with_tail.size(); ++i) {
        const std::uint32_t word = dword_at(with_tail, i);
        to(word);
        if (const auto import = m.imports.find(word); import != m.imports.end() && argc_)   // (how many arguments the import removes)
            imports += std::format(" {:x}:{}", word, argc_(import->second.dll, import->second.name).value_or(-1));
        const std::uint32_t next = lo + static_cast<std::uint32_t>(i);
        if ((with_tail[i] == 0xE8 || with_tail[i] == 0xE9) && i + 5 <= with_tail.size()) to(next + 5 + dword_at(with_tail, i + 1));
        if (with_tail[i] == 0x0F && i + 6 <= with_tail.size() && (with_tail[i + 1] & 0xF0) == 0x80) to(next + 6 + dword_at(with_tail, i + 2));
    }
    leads.erase(index);
    p.leads.assign(leads.begin(), leads.end());
    p.digest = std::format("{:x}-{:x} {}{}", lo, hi, crypto::to_hex(crypto::sha1(with_tail)), imports);
    return p;
}

const Win32Footprints::Footprint& Win32Footprints::of(std::uint64_t func) const {
    const std::lock_guard<std::mutex> guard(lock_);
    const auto [it, first] = footprints_.try_emplace(func);
    Footprint& f = it->second;
    if (!first) return f;
    if (func < lo_ || func >= hi_) return f;   // (not in the program's code: no footprint)
    std::vector<char> in(starts_.size(), 0);
    std::vector<std::size_t> todo{piece_of(func)};
    in[todo.back()] = 1;
    while (!todo.empty()) {
        const std::size_t next = todo.back();
        todo.pop_back();
        for (const std::size_t other : piece(next).leads)
            if (!in[other]) {
                in[other] = 1;
                todo.push_back(other);
            }
    }
    crypto::Hasher h(crypto::Hasher::Algorithm::Sha1);
    h.update(as_bytes(shape_));
    for (std::size_t i = 0; i < in.size(); ++i) {
        if (!in[i]) continue;
        h.update(as_bytes("|" + piece(i).digest));
        const std::uint64_t lo = starts_[i], hi = i + 1 < starts_.size() ? starts_[i + 1] : hi_;
        if (!f.places.empty() && f.places.back().second == lo) f.places.back().second = hi;
        else f.places.emplace_back(lo, hi);
    }
    f.digest = crypto::to_hex(h.finish());
    return f;
}

bool Win32Footprints::holds(const Footprint& footprint, const emulate::native_trace::TraceRecord& record) const {
    const auto inside = [&](std::uint64_t lo, std::uint64_t hi) {   // (nothing of the program's code, or all of it in the footprint)
        if (hi <= lo_ || lo >= hi_) return true;
        const auto after = std::upper_bound(footprint.places.begin(), footprint.places.end(), lo, [](std::uint64_t at, const auto& p) { return at < p.first; });
        return after != footprint.places.begin() && hi <= std::prev(after)->second;
    };
    if (footprint.digest.empty()) return false;
    for (const auto& [address, text] : record.mnemonics)
        if (!inside(address, address + 1)) return false;
    for (const emulate::native_trace::AddressRange& read : record.watched)
        if (!inside(read.lo, read.hi)) return false;
    // (what a write leaves is compared with what was there: a write is a read too, and one not recorded is not known to be inside)
    for (const auto& write : record.lean_writes)
        if (!inside(write.addr, write.addr + std::max<std::uint64_t>(write.size, 1))) return false;
    for (const auto& write : record.mem_writes)
        if (!inside(write.addr, write.addr + std::max<std::uint64_t>(write.size, 1))) return false;
    return !record.writes_seen || *record.writes_seen <= static_cast<std::int64_t>(record.lean_writes.size() + record.mem_writes.size());
}

const Win32Footprints* Win32Lane::Context::footprints() const {
    const std::lock_guard<std::mutex> guard(footprints_lock_);
    if (footprints_ || footprints_failed_) return footprints_.get();
    try {
        // the rest of what a run or the choice of its inputs is given of the program: where its image and its variables are, its thunks
        const auto [lo, hi] = image_span(original);
        std::string surroundings = std::format("{:x}-{:x}", lo, hi);
        for (const auto& [from, to] : writable(original)) surroundings += std::format(" {:x}-{:x}", from, to);
        for (const guided::MemInit& m : data_filled()) surroundings += std::format(" {:x}+{:x}", m.address, m.data.size());
        for (const auto& [va, name] : stubs.at) {
            const auto argc = stubs.argc.find(name);
            surroundings += std::format(" {:x}:{}", va, argc == stubs.argc.end() ? -2 : argc->second.value_or(-1));
        }
        auto lease = tracers.acquire();
        footprints_ = std::make_unique<const Win32Footprints>(lease.get().load(fs::to_text(original)), surroundings, import_argc);
    } catch (const Error&) {   // a program the emulator cannot load has no footprints: every verdict is for it alone
        footprints_failed_ = true;
    }
    return footprints_.get();
}

bool Win32Lane::Context::note_run(std::uint64_t func, const emulate::native_trace::TraceRecord& record) const {
    const Win32Footprints* all = footprints();
    const bool inside = all != nullptr && all->holds(all->of(func), record);
    if (!inside) note_stray(func);
    return inside;
}

void Win32Lane::Context::note_stray(std::uint64_t func) const {
    const std::lock_guard<std::mutex> guard(lock);
    strayed_.insert(func);
}

bool Win32Lane::Context::strayed(std::uint64_t func) const {
    const std::lock_guard<std::mutex> guard(lock);
    return strayed_.contains(func);
}

}  // namespace cb::verify::lanes
