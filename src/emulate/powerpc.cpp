// emulate/powerpc.cpp -- see powerpc.hpp.
#include "emulate/powerpc.hpp"

#include "core/intmath.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <format>
#include <limits>
#include <mutex>

namespace cb::emulate::powerpc {

namespace {

constexpr std::uint64_t kM64 = ~std::uint64_t{0};
constexpr std::uint64_t kQuietNan = 0x7FF8000000000000ull;   // a quiet NaN
constexpr std::uint64_t kM32 = 0xFFFFFFFFull;

// The D-form loads and stores by opcode, as the branch log reads them.
struct LoadSpec {
    unsigned size;
    bool sign;
    bool update;
};
struct StoreSpec {
    unsigned size;
    bool update;
};

std::optional<LoadSpec> load_spec(unsigned op) {
    switch (op) {
        case 32: return LoadSpec{4, false, false};   // lwz
        case 33: return LoadSpec{4, false, true};    // lwzu
        case 34: return LoadSpec{1, false, false};   // lbz
        case 35: return LoadSpec{1, false, true};    // lbzu
        case 40: return LoadSpec{2, false, false};   // lhz
        case 41: return LoadSpec{2, false, true};    // lhzu
        case 42: return LoadSpec{2, true, false};    // lha
        case 43: return LoadSpec{2, true, true};     // lhau
        default: return std::nullopt;
    }
}

std::optional<StoreSpec> store_spec(unsigned op) {
    switch (op) {
        case 36: return StoreSpec{4, false};   // stw
        case 37: return StoreSpec{4, true};    // stwu
        case 38: return StoreSpec{1, false};   // stb
        case 39: return StoreSpec{1, true};    // stbu
        case 44: return StoreSpec{2, false};   // sth
        case 45: return StoreSpec{2, true};    // sthu
        default: return std::nullopt;
    }
}

}  // namespace

std::string_view to_text(StopReason reason) {
    switch (reason) {
        case StopReason::Alignment: return "alignment";
        case StopReason::Invalid: return "invalid";
        case StopReason::Memory: return "memory";
        case StopReason::Syscall: return "syscall";
        case StopReason::Trap: return "trap";
        case StopReason::Unsupported: return "unsupported";
    }
    return "unsupported";
}

Fault::Fault(StopReason reason) : EmulationError(std::string("powerpc: ") + std::string(to_text(reason))), reason_(reason) {}

// ---- arithmetic helpers --------------------------------------------------------------------------------------------

std::uint64_t mask(unsigned mb, unsigned me) {
    const std::uint64_t from_mb = mb == 0 ? kM64 : (std::uint64_t{1} << (64 - mb)) - 1;   // bits mb..63 (the low 64 - mb bits)
    const std::uint64_t below_me = (std::uint64_t{1} << (63 - me)) - 1;                   // bits me+1..63
    return mb <= me ? (from_mb & ~below_me) : (from_mb | ~below_me);
}

std::uint64_t rotl64(std::uint64_t v, unsigned n) {
    n &= 63;
    return n ? std::rotl(v, static_cast<int>(n)) : v;
}

std::uint64_t rotl32(std::uint64_t v, unsigned n) {
    const std::uint64_t r = std::rotl(static_cast<std::uint32_t>(v), static_cast<int>(n & 31));
    return r | (r << 32);
}

std::uint64_t sign_extend(std::uint64_t v, unsigned bits) { return static_cast<std::uint64_t>(cb::sext(v, bits)); }

double to_double(std::uint64_t bits) { return std::bit_cast<double>(bits); }
std::uint64_t to_bits(double x) { return std::bit_cast<std::uint64_t>(x); }

double round_to_single(double x) { return static_cast<double>(static_cast<float>(x)); }

double arithmetic_nan(double result, std::span<const double> operands) {
    if (!std::isnan(result)) return result;
    for (const double x : operands)
        if (std::isnan(x)) return to_double(to_bits(x) | 0x0008000000000000ull);   // (quieted, its sign and payload kept)
    return to_double(kQuietNan);
}

// ---- Machine -------------------------------------------------------------------------------------------------------

PageImage PageImage::of(std::span<const Region> regions) {
    auto pages = std::make_shared<std::unordered_map<std::uint32_t, Page>>();
    for (const Region& region : regions) {
        std::size_t pos = 0;
        while (pos < region.data.size()) {
            const std::uint32_t a = static_cast<std::uint32_t>(region.address + pos);
            const std::size_t off = a & (kPageSize - 1);
            const std::size_t n = std::min<std::size_t>(kPageSize - off, region.data.size() - pos);
            auto [it, inserted] = pages->try_emplace(a >> 12);
            if (inserted) it->second.fill(0);
            std::memcpy(it->second.data() + off, region.data.data() + pos, n);
            pos += n;
        }
    }
    PageImage image;
    image.pages_ = std::move(pages);
    return image;
}

const Page* PageImage::find(std::uint32_t page_number) const {
    if (!pages_) return nullptr;
    const auto it = pages_->find(page_number);
    return it == pages_->end() ? nullptr : &it->second;
}

Machine::Machine(std::span<const Region> regions, PageImage shared) : shared_(std::move(shared)) {
    for (const Region& region : regions) load(region.address, region.data);
}

void Machine::set_under(PageImage under) {
    under_ = std::move(under);
    ro_key_ = ~0u;
}

void Machine::load(std::uint32_t va, ByteView data) {
    std::size_t pos = 0;
    while (pos < data.size()) {
        const std::uint32_t a = static_cast<std::uint32_t>(va + pos);
        Page& page = page_for_write(a >> 12);
        const std::size_t off = a & (kPageSize - 1);
        const std::size_t n = std::min<std::size_t>(kPageSize - off, data.size() - pos);
        std::memcpy(page.data() + off, data.data() + pos, n);
        pos += n;
    }
}

Page& Machine::page_for_write(std::uint32_t key) {
    if (rw_key_ == key) return *rw_page_;
    auto it = pages_.find(key);
    if (it == pages_.end()) {
        if (pages_.size() >= kMaxPages) throw Fault(StopReason::Memory);
        const Page* base = shared_.find(key);
        if (base == nullptr) base = under_.find(key);
        auto page = std::make_unique<Page>();
        if (base != nullptr) {
            *page = *base;
        } else {
            page->fill(0);
        }
        it = pages_.emplace(key, std::move(page)).first;
        ro_key_ = ~0u;   // a page that was read from the shared image is shadowed now
    }
    rw_key_ = key;
    rw_page_ = it->second.get();
    return *rw_page_;
}

const Page& Machine::page_for_read(std::uint32_t key) {
    if (rw_key_ == key) return *rw_page_;
    if (ro_key_ == key) return *ro_page_;
    const auto it = pages_.find(key);
    if (it != pages_.end()) {
        rw_key_ = key;
        rw_page_ = it->second.get();
        return *rw_page_;
    }
    const Page* base = shared_.find(key);
    if (base == nullptr) base = under_.find(key);
    if (base != nullptr) {   // read, not written: not copied
        ro_key_ = key;
        ro_page_ = base;
        return *base;
    }
    return page_for_write(key);   // memory nobody gave: a zero page, created by being touched
}

const Page* Machine::peek(std::uint32_t address) const {
    const std::uint32_t key = address >> 12;
    if (const auto it = pages_.find(key); it != pages_.end()) return it->second.get();
    if (const Page* p = shared_.find(key)) return p;
    return under_.find(key);
}

const Page* Machine::find_written(std::uint32_t page_number) const {
    const auto it = pages_.find(page_number);
    return it == pages_.end() ? nullptr : it->second.get();
}

const Page* Machine::find_unwritten(std::uint32_t page_number) const {
    if (const Page* p = shared_.find(page_number)) return p;
    return under_.find(page_number);
}

std::uint64_t Machine::read(std::uint32_t address, unsigned size) {
    if (!devices_.empty() && in_device(address)) return device_read(address, size);
    const unsigned off = address & (kPageSize - 1);
    std::uint64_t v = 0;
    if (off + size <= kPageSize) {
        const Page& page = page_for_read(address >> 12);
        for (unsigned i = 0; i < size; ++i) v = v << 8 | page[off + i];
        return v;
    }
    for (unsigned i = 0; i < size; ++i) {   // across a page boundary: each byte finds its own page
        const std::uint32_t x = address + i;
        v = v << 8 | page_for_read(x >> 12)[x & (kPageSize - 1)];
    }
    return v;
}

void Machine::write(std::uint32_t address, unsigned size, std::uint64_t value) {
    if (!devices_.empty() && in_device(address)) {
        device_write(address, size, value);
        return;
    }
    const bool track = !(kStackLow <= address && address < kStackTop);   // what the stack holds is not the function's output
    for (unsigned i = 0; i < size; ++i) {
        const std::uint32_t x = address + i;
        const std::uint8_t byte = static_cast<std::uint8_t>(value >> (8 * (size - 1 - i)));
        Page& page = page_for_write(x >> 12);
        std::uint8_t& slot = page[x & (kPageSize - 1)];
        if (track) {
            if (auto* old = writes_.find(x)) {
                old->second = byte;
            } else {
                writes_.insert_or_assign(x, std::pair<std::uint8_t, std::uint8_t>{slot, byte});
            }
        }
        slot = byte;
    }
}

bool Machine::in_device(std::uint32_t address) const {
    for (const AddressRange& range : devices_)
        if (range.contains(address)) return true;
    return false;
}

// A hardware register is not memory: a read answers how many times it has been read (so a loop that waits for a bit to change ends, the
// same way on both sides of a comparison) and a write is only logged.
std::uint64_t Machine::device_read(std::uint32_t address, unsigned size) {
    const std::uint64_t value = io_reads_[address]++ & (size >= 8 ? ~std::uint64_t{0} : (std::uint64_t{1} << (8 * size)) - 1);
    io_.push_back({address, size, value, false});
    return value;
}

void Machine::device_write(std::uint32_t address, unsigned size, std::uint64_t value) {
    io_.push_back({address, size, value & (size >= 8 ? ~std::uint64_t{0} : (std::uint64_t{1} << (8 * size)) - 1), true});
}

void Machine::set_cr(unsigned field, unsigned bits) {
    const unsigned shift = 28 - 4 * field;
    cr = (cr & ~(0xFu << shift)) | (bits << shift);
}

// ---- fills ---------------------------------------------------------------------------------------------------------

std::optional<Fill> fill_from_text(std::string_view name) {
    if (name == "pointers") return Fill::Pointers;
    if (name == "counts") return Fill::Counts;
    if (name == "text") return Fill::Text;
    return std::nullopt;
}

Bytes filled(Fill kind, std::size_t size) {
    Bytes out;
    out.reserve(size);
    switch (kind) {
        case Fill::Pointers:
            for (std::size_t a = 0; a < size; ++a) {   // every word holds the address 0x100 past itself
                const std::uint32_t word = kArgsBase + static_cast<std::uint32_t>(a & ~std::size_t{3}) + 0x100;
                out.push_back(static_cast<std::uint8_t>(word >> (8 * (3 - (a & 3)))));
            }
            break;
        case Fill::Counts:
            for (std::size_t a = 0; a < size; ++a) {   // words 1, 2, 3, ...
                const std::uint32_t word = static_cast<std::uint32_t>(a / 4 + 1);
                out.push_back(static_cast<std::uint8_t>(word >> (8 * (3 - (a & 3)))));
            }
            break;
        case Fill::Text:
            for (std::size_t a = 0; a < size; ++a) out.push_back(a % 24 == 23 ? 0 : static_cast<std::uint8_t>(0x41 + a % 24));
            break;
        case Fill::None: break;
    }
    return out;
}

const PageImage& fill_image(Fill kind) {
    static std::mutex mutex;
    static PageImage images[4];   // by Fill, built when first asked for
    static bool built[4] = {false, false, false, false};
    const std::lock_guard<std::mutex> lock(mutex);
    const std::size_t i = static_cast<std::size_t>(kind);
    if (!built[i]) {
        if (kind != Fill::None) {
            const Region region{kArgsBase, filled(kind)};
            images[i] = PageImage::of(std::span<const Region>(&region, 1));
        }
        built[i] = true;
    }
    return images[i];
}

// ---- the branch log --------------------------------------------------------------------------------------------------

// The branch log of run(branches=true), for an input generator (verify/guided): each conditional branch -- (address, taken,
// compare) -- where compare is what the last compare into the condition field it tests compared, or none when that field
// was last set some other way. A register's "where" is the memory it was last loaded from, if nothing has written it since.
CompareTracker::Pending CompareTracker::before(const Machine& m, std::uint32_t w) {
    const unsigned op = w >> 26;
    const unsigned rt = (w >> 21) & 31, ra = (w >> 16) & 31, rb = (w >> 11) & 31;
    const unsigned xo = (w >> 1) & 0x3FF;
    const auto& r = m.r;
    Pending p;
    p.cr = m.cr;
    if (op == 10 || op == 11 || (op == 31 && (xo == 0 || xo == 32))) {
        const unsigned size = (rt & 1) ? 8 : 4;
        const std::uint64_t mask = size == 8 ? kM64 : kM32;
        Compare c;
        c.size = size;
        c.a = r[ra] & mask;
        c.a_from = where(ra, size);
        if (op == 11) {
            c.b = sign_extend(w & 0xFFFF, 16) & mask;
        } else if (op == 10) {
            c.b = w & 0xFFFF;
        } else {
            c.b = r[rb] & mask;
            c.b_from = where(rb, size);
        }
        p.compare = std::pair<unsigned, Compare>{rt >> 2, c};
    } else if ((op == 16 || (op == 19 && xo == 16)) && (rt & 0x14) != 0x14) {
        if (!(rt & 16)) p.branch = ra >> 2;   // (the field it tests; none: the counter alone)
    } else if (load_spec(op) || (op == 58 && ((w & 3) == 0 || (w & 3) == 2))) {
        p.size = load_spec(op) ? load_spec(op)->size : ((w & 3) == 0 ? 8 : 4);
        const std::uint64_t d = sign_extend(w & (op == 58 ? 0xFFFC : 0xFFFF), 16);
        p.address = static_cast<std::uint32_t>((ra ? r[ra] : 0) + d);
        p.load_reg = rt;
    }
    return p;
}

void CompareTracker::after(const Machine& m, std::uint32_t pc, std::uint32_t w, const Pending& p) {
    const unsigned op = w >> 26;
    const unsigned rt = (w >> 21) & 31, ra = (w >> 16) & 31;
    const unsigned xo = (w >> 1) & 0x3FF;
    if (p.compare) {
        field_[p.compare->first] = p.compare->second;
    } else if (p.cr != m.cr) {   // a field set by something else
        for (unsigned f = 0; f < 8; ++f) {
            if (((p.cr ^ m.cr) >> (28 - 4 * f)) & 0xF) field_[f].reset();
        }
    }
    if (op == 16 || (op == 19 && xo == 16)) {
        if ((rt & 0x14) != 0x14 && events.size() < kCap) {
            events.push_back({pc, m.pc != pc + 4, p.branch ? field_[*p.branch] : std::nullopt});
        }
    } else if (!p.compare) {
        if (!(store_spec(op) && !store_spec(op)->update)) loaded_[rt].reset();   // (a plain store writes no register)
        loaded_[ra].reset();
        if (p.size != 0 && p.load_reg != ra) loaded_[p.load_reg] = Loaded{p.address, p.size};
    }
}

std::optional<std::uint32_t> CompareTracker::where(unsigned reg, unsigned size) const {
    const auto& at = loaded_[reg];
    if (!at || at->size < size) return std::nullopt;
    return static_cast<std::uint32_t>(at->address + (at->size > size ? at->size - size : 0));
}

// ---- running a function --------------------------------------------------------------------------------------------

std::string RunResult::exit_text() const {
    switch (exit) {
        case Exit::None: return "none";
        case Exit::Ret: return "ret";
        case Exit::Exception: return std::format("exception:{}", stopped ? to_text(*stopped) : std::string_view("unsupported"));
    }
    return "none";
}

cb::emulate::Run record(const RunResult& result) {
    cb::emulate::Run run;
    run.exit = result.exit_text();
    run.results["r3"] = result.ret;
    run.results["f1"] = result.fret;
    for (const ByteWrite& w : result.writes) {
        cb::emulate::MemoryWrite write;
        write.address = w.address;
        write.size = 1;
        write.value = w.after;
        write.old = w.before;
        run.writes.push_back(write);
    }
    for (const Call& c : result.calls) {
        cb::emulate::Call call;
        call.name = c.name;
        call.args = std::vector<std::int64_t>();
        for (std::uint64_t a : c.args) call.args->push_back(static_cast<std::int64_t>(a));
        run.calls.push_back(std::move(call));
    }
    if (result.machine) {
        const Machine& m = *result.machine;
        cb::emulate::Preserved preserved;
        for (unsigned i = 14; i < 32; ++i) preserved[std::format("r{}", i)] = {kSavedRegisterBase + i, m.r[i]};
        preserved["r1"] = {std::uint64_t{kEntryStackPointer}, m.r[1]};
        run.preserved = std::move(preserved);
    }
    for (std::uint32_t a : result.path) run.path.push_back(a);
    run.steps = result.steps;
    run.truncated = result.truncated;
    run.endian = cb::emulate::Endian::Big;
    run.raw = result;
    return run;
}
}  // namespace cb::emulate::powerpc
