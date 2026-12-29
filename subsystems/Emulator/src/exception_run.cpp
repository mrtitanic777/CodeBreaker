// emulate/exception_run.cpp -- see exception_run.hpp.
// cb-unity: alone
#include "emulate/exception_run.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <memory>

#include "core/crypto.hpp"
#include "core/error.hpp"
#include "emulate/unicorn_uc.hpp"

namespace cb::emulate::exceptions {

namespace {

constexpr std::uint32_t kPage = 0x1000;
constexpr std::uint32_t kStack = 0x300000, kStackBytes = 0x40000, kTop = kStack + kStackBytes - 0x2000;   // (the thread's block is the first page)
constexpr std::uint32_t kImports = 0xE1000000, kEach = 0x10;
constexpr std::uint32_t kOutermost = kTop + 0x400;   // the frame that was there before the function's: nothing it is asked is answered
constexpr std::uint32_t kReturn = 0xDEAD0000, kAnswered = 0xDEAE0000;   // where the function returns to, and a handler: nothing is there
constexpr std::uint32_t kViolation = 0xC0000005;
constexpr std::array<std::uint32_t, 4> kKept = {0xB0B0B0B0, 0x51515151, 0xD1D1D1D1, 0xBDBDBDBD};
constexpr int kMostExceptions = 12;

struct Registers {
    int eax, ecx, edx, ebx, esp, ebp, esi, edi, eip, eflags, fs, gdtr;
};
const Registers& registers() {
    static const Registers r = [] {
        const auto id = [](std::string_view name) {
            const auto found = unicorn_uc::x86_register(name);
            CB_ASSERT(found.has_value(), "an x86 register Unicorn does not name");
            return *found;
        };
        return Registers{id("EAX"), id("ECX"), id("EDX"), id("EBX"), id("ESP"), id("EBP"), id("ESI"), id("EDI"), id("EIP"), id("EFLAGS"), id("FS"), id("GDTR")};
    }();
    return r;
}

Bytes word(std::uint32_t v) { return {static_cast<std::uint8_t>(v), static_cast<std::uint8_t>(v >> 8), static_cast<std::uint8_t>(v >> 16), static_cast<std::uint8_t>(v >> 24)}; }

class Machine {
public:
    Machine(const Image& image, const How& how) : image_(image), how_(how), uc_(unicorn_uc::open_x86(32)) {
        const std::uint32_t low = image.low & ~(kPage - 1), high = (image.high + kPage - 1) & ~(kPage - 1);
        map_the_rest(low, high);
        for (const Image::Part& p : image.parts) uc_->mem_write(p.at, p.bytes);
        uc_->mem_map(kScratch, kScratchBytes);
        uc_->mem_map(kStack, kStackBytes);
        if (how.held != 0) uc_->mem_write(kScratch, filled(how.held, kScratchBytes));
        if (how.before != 0) uc_->mem_write(kStack + kPage, filled(how.before, kTop - kStack - kPage));
        point_fs();
        const auto room = static_cast<std::uint32_t>((image.imports.size() * kEach + kPage) & ~std::size_t{kPage - 1});
        uc_->mem_map(kImports, room);
        std::uint32_t at = kImports;
        for (const auto& [slot, name] : image.imports) {   // mov eax, answer / ret n
            const std::int64_t takes = how.argument_bytes ? how.argument_bytes(name).value_or(0) : 0;
            Bytes code{0xB8};
            append(code, word(how.answer));
            append(code, Bytes{0xC2, static_cast<std::uint8_t>(takes), static_cast<std::uint8_t>(takes >> 8)});
            if (is_unwind(name)) code = {0x31, 0xC0, 0xC2, 0x10, 0x00};
            uc_->mem_write(at, code);
            uc_->mem_write(slot, word(at));
            names_.push_back(name);
            at += kEach;
        }
        uc_->hook_add_code([this](core16::Uc&, std::uint64_t a, std::uint32_t) { step(static_cast<std::uint32_t>(a)); }, 1, 0);   // (all of it)
        if (image.unwind) {   // (the module's own, and its rebuild)
            const Bytes answers{0x31, 0xC0, 0xC2, 0x10, 0x00};
            uc_->mem_write(*image.unwind, answers);
            for (const auto& [at_rebuilt, was] : image.originals)
                if (was == *image.unwind) uc_->mem_write(at_rebuilt, answers);
        }
    }

    Outcome run(std::uint32_t function) {
        const Registers& r = registers();
        const std::uint32_t esp = kTop;
        Bytes frame = word(kReturn);
        for (std::uint32_t i = 0; i < 12; ++i) append(frame, word(i < how_.arguments.size() ? how_.arguments[i] : 0x7100 + i));
        uc_->mem_write(esp, frame);
        put(0, kOutermost);
        uc_->mem_write(kOutermost, Bytes(8, 0xFF));
        put(r.ebx, kKept[0], r.esi, kKept[1], r.edi, kKept[2], r.ebp, kKept[3]);
        if (how_.ecx) uc_->reg_write(r.ecx, *how_.ecx);
        if (how_.edx) uc_->reg_write(r.edx, *how_.edx);
        uc_->reg_write(r.esp, esp);
        const std::vector<Bytes> before = compared();
        go(function);
        out_.result = get(r.eax);
        out_.taken = static_cast<std::int32_t>(get(r.esp) - esp);
        out_.kept = get(r.ebx) == kKept[0] && get(r.esi) == kKept[1] && get(r.edi) == kKept[2] && get(r.ebp) == kKept[3];
        out_.result = original_of(out_.result);
        out_.points = elsewhere(out_.result);
        out_.leftover = out_.result == kOutermost;
        out_.memory = left_changed(before);
        return out_;
    }

private:
    // The address of a rebuilt function is the original's; any other number is itself.
    std::uint32_t original_of(std::uint32_t v) const {
        const auto found = image_.originals.find(v);
        return found == image_.originals.end() ? v : found->second;
    }
    // An address that is another one in another build: on the stack, or in a module that is not the original.
    bool elsewhere(std::uint32_t v) const { return (v >= kStack && v < kStack + kStackBytes) || (v >= image_.own.first && v < image_.own.second); }

    // (the module's addresses, but only where it has something: a rebuild beside its original has a wide gap between them)
    void map_the_rest(std::uint32_t low, std::uint32_t high) {
        std::vector<std::pair<std::uint32_t, std::uint32_t>> spans;
        for (const Image::Part& p : image_.parts) spans.emplace_back(p.at & ~(kPage - 1), (p.at + std::max(static_cast<std::uint32_t>(p.bytes.size()), 1u) + kPage - 1) & ~(kPage - 1));
        std::ranges::sort(spans);
        std::uint32_t mapped = low;
        for (const auto& [from, to] : spans) {
            const std::uint32_t start = std::max(from, mapped), end = std::min(to, high);
            if (start < end) uc_->mem_map(start, end - start), mapped = end;
        }
    }

    static Bytes filled(std::uint32_t v, std::size_t size) {
        Bytes out;
        out.reserve(size);
        while (out.size() < size) append(out, word(v));
        return out;
    }

    std::vector<Bytes> compared() {
        std::vector<Bytes> out{uc_->mem_read(kScratch, kScratchBytes)};
        for (const Image::Part& p : image_.parts)
            if (p.compared) out.push_back(uc_->mem_read(p.at, p.bytes.size()));
        return out;
    }
    std::string left_changed(const std::vector<Bytes>& before) {
        const std::vector<Bytes> after = compared();
        std::string s;
        for (std::size_t k = 0; k < after.size(); ++k)
            for (std::size_t i = 0; i + 4 <= after[k].size(); i += 4) {
                if (noted_for_a_debugger(before[k], i)) continue;
                if (std::equal(after[k].begin() + static_cast<std::ptrdiff_t>(i), after[k].begin() + static_cast<std::ptrdiff_t>(i + 4), before[k].begin() + static_cast<std::ptrdiff_t>(i))) continue;
                const std::uint32_t v = original_of(dword(after[k], i));
                s += elsewhere(v) ? std::format("{}:{:x}=S ", k, i) : std::format("{}:{:x}={:x} ", k, i, v);
            }
        return s.empty() ? s : crypto::to_hex(crypto::sha1(Bytes(s.begin(), s.end()))).substr(0, 8);
    }
    // Microsoft's C library notes for a debugger where each handler is (_NLG_Destination: this number, and three more that it fills in). That is its
    // doing, not the function's: a rebuild has another library.
    static bool noted_for_a_debugger(const Bytes& b, std::size_t i) {
        constexpr std::uint32_t kNlg = 0x19930520;
        return (i >= 4 && dword(b, i - 4) == kNlg) || (i >= 8 && dword(b, i - 8) == kNlg) || (i >= 12 && dword(b, i - 12) == kNlg);
    }
    static std::uint32_t dword(const Bytes& b, std::size_t i) {
        return static_cast<std::uint32_t>(b[i]) | static_cast<std::uint32_t>(b[i + 1]) << 8 | static_cast<std::uint32_t>(b[i + 2]) << 16 | static_cast<std::uint32_t>(b[i + 3]) << 24;
    }

    static bool is_unwind(std::string_view name) { return name.ends_with("RtlUnwind"); }
    std::uint32_t get(int reg) const { return static_cast<std::uint32_t>(uc_->reg_read(reg)); }
    void put(int a, std::uint32_t av, int b, std::uint32_t bv, int c, std::uint32_t cv, int d, std::uint32_t dv) {
        uc_->reg_write(a, av), uc_->reg_write(b, bv), uc_->reg_write(c, cv), uc_->reg_write(d, dv);
    }
    void put(std::uint32_t of_thread, std::uint32_t v) { uc_->mem_write(kStack + of_thread, word(v)); }
    std::uint32_t at(std::uint32_t a) const {
        return dword(uc_->mem_read(a, 4), 0);
    }

    void point_fs() {   // (Unicorn takes the base of a segment only from a descriptor)
        const Registers& r = registers();
        const Bytes data = {0xFF, 0xFF, kStack & 0xFF, (kStack >> 8) & 0xFF, (kStack >> 16) & 0xFF, 0x93, 0xCF, kStack >> 24};
        uc_->mem_write(kStack + 8, data);
        uc_->reg_write_descriptor(r.gdtr, {0, kStack, 15, 0});
        uc_->reg_write(r.fs, 8);
        uc_->reg_write_descriptor(r.gdtr, {0, 0, 0, 0});
        uc_->mem_write(kStack + 8, Bytes(8, 0));
    }

    // RtlUnwind(frame, ...): that frame is the first again.
    void unwind() { put(0, at(get(registers().esp) + 4)); }

    bool in_own(std::uint32_t a) const {
        return std::ranges::any_of(how_.own, [a](const auto& span) { return a >= span.first && a < span.second; });
    }

    // Each instruction, before it runs.
    void step(std::uint32_t a) {
        const bool own = in_own(a);
        const bool unwinds = image_.unwind && original_of(a) == *image_.unwind;
        if (unwinds) unwind();
        if (was_own_ && !own && jumps_to_import(a)) return;   // (a linker's stub is on the way to what is called)
        const bool left = was_own_ && !own && !unwinds;
        was_own_ = own;
        const bool import = a >= kImports && a < kImports + names_.size() * kEach;
        if (import) called(a);
        const Registers& r = registers();
        if (!left || (import && is_unwind(names_[(a - kImports) / kEach])) || !in_own(at(get(r.esp))) || of_the_compiler(a)) return;   // (a return, not a call)
        if (++count_ == how_.raises) {
            raise_ = true;
            uc_->emu_stop();
            return;
        }
        if (import || !how_.stand_in) return;
        if (const auto takes = how_.stand_in(original_of(a))) {
            out_.calls.push_back(std::format("{:x}", original_of(a)));
            const std::uint32_t esp = get(r.esp);
            answered_ = at(esp);
            uc_->reg_write(r.eax, how_.answer);
            uc_->reg_write(r.esp, esp + 4 + static_cast<std::uint32_t>(*takes));
            uc_->emu_stop();
        }
    }

    // `jmp [slot]`, the slot an import's.
    bool jumps_to_import(std::uint32_t a) const {
        if (a >= kImports) return false;
        const Bytes b = uc_->mem_read(a, 6);
        return b[0] == 0xFF && b[1] == 0x25 && image_.imports.contains(dword(b, 2));
    }

    // The compiler's own helpers, which another compiler does without: _local_unwind2 (a `return` in a `__try`) and _chkstk.
    bool of_the_compiler(std::uint32_t a) const {
        if (a >= kImports) return false;
        const Bytes b = uc_->mem_read(a, 16);
        for (std::size_t i = 0; i + 5 <= b.size(); ++i)
            if ((b[i] == 0x6A && b[i + 1] == 0xFE && b[i + 2] == 0x68) || (i < 3 && dword(b, i + 1) == kPage && b[i] == 0x3D)) return true;
        return false;
    }

    void called(std::uint32_t a) {
        if ((a - kImports) % kEach != 0) return;
        const std::size_t n = (a - kImports) / kEach;
        if (is_unwind(names_[n])) return unwind();
        out_.calls.push_back(names_[n].substr(names_[n].find('!') + 1));
    }

    enum class Stop { Returned, Answered, Fault, Endless };
    Stop from(std::uint32_t pc) {
        Stop stop = once(pc);
        for (int n = 0; answered_ && n < 10000; ++n) {   // (a call that was answered: on, behind it)
            const std::uint32_t next = *answered_;
            answered_.reset();
            stop = once(next);
        }
        return answered_ ? Stop::Endless : stop;
    }
    Stop once(std::uint32_t pc) {
        const Registers& r = registers();
        raise_ = was_own_ = false;
        answered_.reset();
        try {
            uc_->emu_start(pc, kReturn, 0, how_.steps);
        } catch (const unicorn_uc::UcFault&) {
            const std::uint32_t here = get(r.eip);
            return here == kReturn ? Stop::Returned : here == kAnswered ? Stop::Answered : Stop::Fault;
        }
        if (raise_) return Stop::Fault;
        const std::uint32_t here = get(r.eip);
        return here == kReturn ? Stop::Returned : here == kAnswered ? Stop::Answered : Stop::Endless;
    }

    void go(std::uint32_t pc) {
        const Registers& r = registers();
        Stop stop = from(pc);
        while (stop == Stop::Fault) {
            if (++out_.raised > kMostExceptions) return void(out_.end = Outcome::End::Endless);
            // the exception's record and the registers as they were, below all the function has on the stack
            const std::uint32_t eip = get(r.eip), top = (get(r.esp) - 0x800) & ~std::uint32_t{0xF};
            if (top < kStack + 0x2000 || top >= kStack + kStackBytes) return void(out_.end = Outcome::End::Lost);
            const std::uint32_t record = top, context = top + 0x80, pointers = top + 0x60;
            Bytes said = word(kViolation);
            for (const std::uint32_t v : {0u, 0u, eip, 2u, 0u, 0u}) append(said, word(v));
            uc_->mem_write(record, said);
            Bytes state(0x2CC, 0);
            const auto keep = [&](std::size_t where, std::uint32_t v) { std::ranges::copy(word(v), state.begin() + static_cast<std::ptrdiff_t>(where)); };
            keep(0x00, 0x10007);
            keep(0x9C, get(r.edi)), keep(0xA0, get(r.esi)), keep(0xA4, get(r.ebx)), keep(0xA8, get(r.edx)), keep(0xAC, get(r.ecx)), keep(0xB0, get(r.eax));
            keep(0xB4, get(r.ebp)), keep(0xB8, eip), keep(0xC0, get(r.eflags)), keep(0xC4, get(r.esp));
            uc_->mem_write(context, state);
            uc_->mem_write(pointers, Bytes(8, 0));
            const int before = out_.raised;
            std::uint32_t frame = at(kStack);
            while (true) {
                if (frame == kOutermost) return void(out_.end = Outcome::End::Unhandled);
                if (frame < kStack || frame + 8 > kStack + kStackBytes) return void(out_.end = Outcome::End::Lost);
                const std::uint32_t next = at(frame), handler = at(frame + 4);
                if (handler < image_.low || handler >= image_.high) return void(out_.end = Outcome::End::Lost);   // (imported)
                Bytes call = word(kAnswered);
                for (const std::uint32_t v : {record, frame, context, pointers}) append(call, word(v));
                uc_->mem_write(top - 0x20, call);
                uc_->reg_write(r.esp, top - 0x20);
                stop = from(handler);
                if (stop != Stop::Answered) break;
                if (get(r.eax) != 1) return void(out_.end = Outcome::End::Unhandled);   // (go on where it was: over and over, here)
                frame = next;
            }
            if (stop != Stop::Endless && out_.raised == before) ++out_.handled;
        }
        out_.end = stop == Stop::Returned ? Outcome::End::Returned : stop == Stop::Endless ? Outcome::End::Endless : Outcome::End::Lost;
    }

    const Image& image_;
    const How& how_;
    std::unique_ptr<core16::Uc> uc_;
    std::vector<std::string> names_;
    Outcome out_;
    int count_ = 0;
    bool raise_ = false, was_own_ = false;
    std::optional<std::uint32_t> answered_;   // where the call that was just answered returns to
};

}  // namespace

Image Image::of(const formats::pe::Image& image) {
    Image out;
    const auto base = static_cast<std::uint32_t>(image.header().image_base);
    out.low = out.high = base;
    for (const formats::pe::Section& s : image.sections()) {
        const std::uint32_t at = base + static_cast<std::uint32_t>(s.virtual_address);
        const std::size_t size = std::min<std::size_t>(s.raw_size, image.data().size() - std::min<std::size_t>(s.raw_ptr, image.data().size()));
        const ByteView raw = image.data().subspan(std::min<std::size_t>(s.raw_ptr, image.data().size()), size);
        out.high = std::max(out.high, at + static_cast<std::uint32_t>(std::max<std::size_t>(s.virtual_size, s.raw_size)));
        Bytes bytes(raw.begin(), raw.end());
        bytes.resize(std::max<std::size_t>(s.virtual_size, s.raw_size));
        out.parts.push_back({at, std::move(bytes), !s.is_code()});
    }
    for (const auto& i : image.imports()) out.imports[static_cast<std::uint32_t>(i.slot_va)] = i.dll + "!" + i.name;
    for (const auto& e : image.exports())
        if (e.name && *e.name == "RtlUnwind") out.unwind = base + e.rva;
    return out;
}

std::optional<std::uint32_t> Image::dword(std::uint32_t at) const {
    for (const Part& p : parts)
        if (at >= p.at && std::size_t{at - p.at} + 4 <= p.bytes.size()) {
            const std::uint8_t* const b = p.bytes.data() + (at - p.at);
            return static_cast<std::uint32_t>(b[0]) | static_cast<std::uint32_t>(b[1]) << 8 | static_cast<std::uint32_t>(b[2]) << 16 | static_cast<std::uint32_t>(b[3]) << 24;
        }
    return std::nullopt;
}

std::optional<std::pair<std::uint32_t, std::uint32_t>> code_with_handlers(const Image& image, std::uint32_t function, const std::function<std::uint32_t(std::uint32_t)>& end_of) {
    // push -1 / push scopetable / push handler, and FS:[0] made to point at them, all at the function's start
    std::optional<std::uint32_t> table;
    bool linked = false;
    std::uint32_t end = end_of(function);
    for (std::uint32_t at = function; at < std::min(function + 0x30, end) && !linked; ++at) {
        const auto here = image.dword(at), next = image.dword(at + 3);
        if (!here || !next) return std::nullopt;
        if (!table && (*here & 0xFFFFFF) == 0x68FF6A && (image.dword(at + 7).value_or(0) & 0xFF) == 0x68) table = next;
        linked = *here == 0x00258964 && (*next & 0xFFFFFF) == 0;   // mov fs:[0], esp
    }
    if (!linked || !table) return std::nullopt;
    for (std::uint32_t i = 0; i < 64; ++i) {
        const auto enclosing = image.dword(*table + 12 * i), filter = image.dword(*table + 12 * i + 4), handler = image.dword(*table + 12 * i + 8);
        if (!enclosing || !filter || !handler || (*enclosing != 0xFFFFFFFF && *enclosing >= i)) break;
        if (*handler <= function || *handler - function > 0x10000 || (*filter != 0 && (*filter <= function || *filter - function > 0x10000))) break;
        for (const std::uint32_t piece : {*filter, *handler})
            if (piece >= end) end = std::max(end, end_of(piece));
    }
    return std::pair{function, end};
}

Image Image::beside(const Image& original) const {
    Image out = original;
    out.low = std::min(low, original.low), out.high = std::max(high, original.high);
    out.own = {low, high};
    for (const Part& p : parts) out.parts.push_back({p.at, p.bytes, false});
    for (const auto& [slot, name] : imports) out.imports.insert_or_assign(slot, name);
    return out;
}

std::string Outcome::said(bool with_result) const {
    static constexpr std::array<std::string_view, 4> kEnds = {"returned", "not handled", "endless", "lost"};
    std::string s = std::format("{}; {} raised, {} handled; calls", kEnds[static_cast<std::size_t>(end)], raised, handled);
    for (const std::string& c : calls) s += " " + c;
    s += "; memory " + (memory.empty() ? std::string("as it was") : memory);
    if (end == End::Returned) s += std::format("; {} off the stack, registers {}", taken, kept ? "kept" : "LOST");
    if (end == End::Returned && with_result) s += points ? std::string(", result: an address") : std::format(", result {:x}", result);
    return s;
}

Outcome run(const Image& image, std::uint32_t function, const How& how) { return Machine(image, how).run(function); }

bool alike(const Outcome& original, const Outcome& rebuilt, bool result) {
    result = result && !original.leftover;
    return original.said(result) == rebuilt.said(result);
}

std::vector<How> ways(const std::function<std::optional<std::int64_t>(std::uint32_t)>& stand_in) {
    std::vector<How> out;
    const std::uint32_t there = kScratch + 0x1000;
    const std::vector<std::vector<std::uint32_t>> arguments = {
        {kNowhere, kNowhere + 0x100, kNowhere + 0x200, kNowhere + 0x300},
        {there, there + 0x400, there + 0x800, there + 0xC00},
        {there, kNowhere, there + 0x800, kNowhere},
        {kNowhere, there, kNowhere, there},
        {there, there + 0x400, kNowhere, 1},
        {kNowhere, 1, 2, 3},
        {there, 4, 1, 0},
        {0, 0, 0, 0},
        {kNowhere + 1, 1, 1, 1},
    };
    for (const std::vector<std::uint32_t>& a : arguments)
        for (const std::uint32_t answer : {0u, 1u}) out.push_back({.arguments = a, .answer = answer});
    for (const int n : {1, 2, 3, 4, 5, 6})
        for (const std::uint32_t answer : {0u, there + 0x200}) out.push_back({.arguments = arguments[1], .answer = answer, .raises = n});
    for (const std::uint32_t held : {1u, 0x300u, kNowhere})
        for (const std::uint32_t answer : {0u, there + 0x200}) out.push_back({.arguments = arguments[1], .answer = answer, .held = held});
    if (!stand_in) return out;
    for (const std::uint32_t held : {0u, 1u})
        for (const std::uint32_t answer : {0u, 1u, there + 0x200, kNowhere})
            for (const int n : {0, 1, 2, 3, 4, 5, 6}) {
                if (n == 0 || answer != 1) out.push_back({.arguments = arguments[1], .answer = answer, .raises = n, .stand_in = stand_in, .held = held});
                if (n == 0) out.push_back({.arguments = arguments[0], .answer = answer, .stand_in = stand_in, .held = held});
            }
    return out;
}

Tried compare(const Side& original, const Side& rebuilt, const std::vector<How>& ways, bool result) {
    Tried out;
    for (How how : ways) {
        ++out.ways;
        how.own = original.own;
        const Outcome a = run(original.image, original.function, how);
        if (a.handled > 0) ++out.handled;
        if (!out.difference.empty()) continue;
        if (how.stand_in && a.end == Outcome::End::Returned && !a.kept) continue;   // (what a stand-in takes off the stack was not what the call gave it)
        how.own = rebuilt.own;
        const Outcome b = run(rebuilt.image, rebuilt.function, how);
        if (alike(a, b, result)) continue;
        how.own = original.own;
        const auto same_with = [&](std::uint32_t before) {
            how.before = before;
            return alike(a, run(original.image, original.function, how), result);
        };
        if (!same_with(1) || !same_with(0xFFFFFFFF)) continue;
        out.difference = std::format("way {}: the original {}; the rebuild {}", out.ways, a.said(result && !a.leftover), b.said(result && !a.leftover));
    }
    return out;
}

}  // namespace cb::emulate::exceptions
