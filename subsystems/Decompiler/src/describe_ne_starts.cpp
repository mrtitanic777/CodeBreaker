// decompile/describe_ne_starts.cpp -- NE: where a 16-bit module's functions start, and how each one returns (see
// describe.hpp).
// cb-unity: alone

#include <algorithm>
#include <deque>
#include <initializer_list>

#include "decompile/data.hpp"
#include "decompile/describe_internal.hpp"

namespace cb::decompile::describe {

using namespace detail;
using formats::ne::Segment;

namespace {

// The bytes of a segment as the file holds them (cut to the file: a table that lies about a segment's length gets what
// is there, the way the loader's reader has always been lenient about it).
ByteView stored_bytes(const formats::ne::Module& m, const Segment& s) {
    ByteView whole = m.data();
    if (s.file_offset == 0 || s.file_offset >= whole.size()) return {};
    return whole.subspan(s.file_offset, std::min<std::uint64_t>(s.length, whole.size() - s.file_offset));
}

// The same as the loader leaves them, with the zeros the file leaves out: MMSYSTEM's segment 11 ends `ret 4` stored as C2 04, and read without its last
// byte the function there had no return and was taken for far.
Bytes loaded_bytes(const formats::ne::Module& m, const Segment& s) {
    const ByteView stored = stored_bytes(m, s);
    Bytes out(stored.begin(), stored.end());
    constexpr std::uint32_t kInstructionTail = 4;
    if (!out.empty() && s.min_alloc > s.length) out.resize(out.size() + std::min<std::uint32_t>(s.min_alloc - s.length, kInstructionTail), 0);
    return out;
}

// Offsets inside one code segment that two or more `call rel16` sites agree on. A stray 0xE8 in data does not
// coincide with another, so an agreed target is a real function start.
std::vector<std::int64_t> near_call_targets(ByteView code) {
    std::map<std::int64_t, std::set<std::int64_t>> sites;   // iterated: ascending
    const std::int64_t n = static_cast<std::int64_t>(code.size());
    for (std::int64_t i = 0; i < n - 2; ++i) {
        if (code[static_cast<std::size_t>(i)] == 0xE8) {
            const auto rel = static_cast<std::int16_t>(word_at(code, i + 1));
            const std::int64_t tgt = (i + 3 + rel) & 0xFFFF;
            if (tgt < n) sites[tgt].insert(i);
        }
    }
    std::vector<std::int64_t> out;
    for (const auto& [target, from] : sites)
        if (from.size() >= 2) out.push_back(target);
    return out;
}

// The entry sequences of Win16 functions (the compilers' and the hand-written ones' alike)
// (`mov bp, sp` has two encodings; OpenWatcom writes the other: seen in our own builds of NETDI, SETUPX and SYSDETMG, taken for the originals. A dialog's procedure of NETDI's
// that only its offset names was the tail of the function before it)
constexpr std::uint8_t kPrologueBytes[6][4] = {{0x55, 0x8B, 0xEC, 0},         // push bp; mov bp, sp
                                               {0x55, 0x89, 0xE5, 0},
                                               {0x45, 0x55, 0x89, 0xE5},
                                               {0x45, 0x55, 0x8B, 0xEC},      // inc bp; push bp; mov bp, sp   (a far frame)
                                               {0x1E, 0x58, 0x90, 0},         // push ds; pop ax; nop          (exported, as in the file)
                                               {0x8C, 0xD8, 0x90, 0}};        // mov ax, ds; nop
constexpr std::size_t kPrologueLength[6] = {3, 3, 4, 4, 3, 3};

bool bytes_at(ByteView code, std::int64_t o, const std::uint8_t* p, std::size_t n) {
    if (o < 0 || static_cast<std::size_t>(o) + n > code.size()) return false;
    return std::equal(p, p + n, code.begin() + o);
}

std::optional<Distance> frame_helper_return(ByteView bytes, std::int64_t at);

bool is_prologue(ByteView code, std::int64_t o) {
    // a call to Windows 1.x's frame helper, which makes the frame (USER's 1:4324, after FOPENICON's `ret`, reached only through a near
    // entry stub's `lea bx, [4324h]`: taken for FOPENICON's tail, it was lost when FOPENICON was rebuilt from C)
    if (o >= 0 && o + 5 <= static_cast<std::int64_t>(code.size()) && code[static_cast<std::size_t>(o)] == 0xE8) {
        const auto at = static_cast<std::size_t>(o);
        const std::int64_t helper = (o + 3 + static_cast<std::int16_t>(code[at + 1] | (code[at + 2] << 8))) & 0xFFFF;
        if (frame_helper_return(code, helper)) return true;
    }
    for (int k = 0; k < 6; ++k)
        if (bytes_at(code, o, kPrologueBytes[k], kPrologueLength[k])) return true;
    const std::int64_t n = static_cast<std::int64_t>(code.size());
    if (o >= 0 && o < n && code[static_cast<std::size_t>(o)] == 0xC8 && o + 4 <= n &&
        (code[static_cast<std::size_t>(o) + 3] == 0 || code[static_cast<std::size_t>(o) + 3] == 1))
        return true;   // enter n, 0|1
    static constexpr std::uint8_t kFarFrame[4] = {0x45, 0x55, 0x8B, 0xEC};
    return o >= 0 && o < n && code[static_cast<std::size_t>(o)] == 0xB8 && bytes_at(code, o + 3, kFarFrame, 4);   // mov ax, DGROUP; inc bp ...
}

bool ends_function(std::string_view m) { return eq_any(m, {"ret", "retf", "iret", "jmp", "ljmp"}); }

// Near call targets in the code reached from `start` (fall-through and jumps followed).
std::set<std::int64_t> calls_followed(const Code16& code, std::int64_t start, std::size_t limit = 20000) {
    std::set<std::int64_t> calls, seen;
    std::vector<std::int64_t> work{start};
    const std::int64_t n = code.size();
    while (!work.empty() && seen.size() < limit) {
        std::int64_t at = work.back();
        work.pop_back();
        while (0 <= at && at < n && !seen.count(at)) {
            const Insn* ins = code.one(at);
            if (!ins) break;
            seen.insert(at);
            const int b0 = ins->bytes[0];
            if (b0 == 0xE8 && ins->size == 3) {
                const auto rel = static_cast<std::int16_t>(ins->bytes[1] | (ins->bytes[2] << 8));
                const std::int64_t t = (at + 3 + rel) & 0xFFFF;
                if (t < n) calls.insert(t);
            } else if (b0 == 0x3E && ins->size == 4 && ins->bytes[1] == 0xE8) {   // (`push cs / ds: call`: a far call the linker made near)
                const auto rel = static_cast<std::int16_t>(ins->bytes[2] | (ins->bytes[3] << 8));
                const std::int64_t t = (at + 4 + rel) & 0xFFFF;
                if (t < n) calls.insert(t);
            } else if (b0 == 0xEB || b0 == 0xE9 || (0x70 <= b0 && b0 <= 0x7F) || (0xE0 <= b0 && b0 <= 0xE3) ||
                       (b0 == 0x0F && 0x80 <= ins->bytes[1] && ins->bytes[1] <= 0x8F)) {
                if (auto v = hex_of(ins->op_str)) {
                    const std::int64_t t = *v & 0xFFFF;
                    if (t < n) work.push_back(t);
                }
            }
            if (ends_function(ins->mn)) break;
            at += ins->size;
        }
    }
    return calls;
}

// Is a zero-ended text at `at`, of three characters or more (`push 0` is "j")? No function starts so: every byte up to a zero one printable.
bool text_at(ByteView bytes, std::int64_t at) {
    for (std::size_t p = static_cast<std::size_t>(at); p < bytes.size(); ++p) {
        const std::uint8_t c = bytes[p];
        if (c == 0) return p >= static_cast<std::size_t>(at) + 3;
        if (!((c >= 0x20 && c < 0x7F) || c == '\t' || c == '\r' || c == '\n')) return false;
    }
    return false;
}

// Is a segment nothing but texts? It starts with one, and of its bytes all but one in fifty are of texts. (Code after a text is code: a module may keep
// its name at the start of a code segment.)
bool of_texts(ByteView bytes) {
    if (!text_at(bytes, 0)) return false;
    const auto other = std::count_if(bytes.begin(), bytes.end(), [](std::uint8_t c) { return !(c == 0 || (c >= 0x20 && c < 0x7F) || c == '\t' || c == '\r' || c == '\n'); });
    return static_cast<std::size_t>(other) * 50 <= bytes.size();
}

// Places in the module's code segments a far pointer names whose offset is a plain number beside a selector fix-up:
// `call far` / `jmp far` (9A/EA, the offset inline), a pointer pushed (`push seg X` / `push n`), or stored as two words
// side by side (`mov [bp+d], n` / `mov [bp+d+2], seg X`, either order). Such a place is a function -- often one nothing
// calls by a near call and the module does not export: a callback (USER's 1:3452, passed to an enumeration from 1:36E8).
// Not seen, it was taken for the tail of the function before it. A pointer to a text is none: NETDI keeps its strings in a code segment of their own
// (54), each passed as `push seg 54 / push n`, and they were 666 of its 1754 functions.
std::set<SegOff> far_pointer_targets(const formats::ne::Module& m, const Segment& s, ByteView code,
                                     const std::map<std::uint16_t, Segment>& segs) {
    std::set<SegOff> out;
    const std::int64_t n = static_cast<std::int64_t>(code.size());
    const std::vector<formats::ne::Relocation> relocations = m.relocations(s);
    auto u16 = [&](std::int64_t at) { return word_at(code, at); };
    auto b = [&](std::int64_t at) -> int { return code[static_cast<std::size_t>(at)]; };
    for (const decompile::data::RelocationPlace& place : decompile::data::places(relocations, code)) {
        const std::int64_t o = place.offset;
        const formats::ne::Relocation& r = relocations[place.record];
        const auto* internal = std::get_if<formats::ne::InternalRef>(&r.target);
        if (place.source != 2 || !internal || internal->segment == 0xFF) continue;
        const auto sit = segs.find(internal->segment);
        if (sit == segs.end() || sit->second.is_data()) continue;
        std::vector<std::int64_t> offs, called;
        if (o >= 3 && (b(o - 3) == 0x9A || b(o - 3) == 0xEA)) called.push_back(u16(o - 2));   // call/jmp far off:seg
        if (o >= 1 && b(o - 1) == 0x68 && o + 5 <= n && b(o + 2) == 0x68) offs.push_back(u16(o + 3));   // push seg / push off
        if (o >= 3 && b(o - 3) == 0xC7 && b(o - 2) == 0x46) {   // mov [bp+d], seg ...
            const int d = b(o - 1);
            if (o >= 8 && b(o - 8) == 0xC7 && b(o - 7) == 0x46 && b(o - 6) == ((d - 2) & 0xFF))
                offs.push_back(u16(o - 5));   // ... after mov [bp+d-2], off
            if (o + 7 <= n && b(o + 2) == 0xC7 && b(o + 3) == 0x46 && b(o + 4) == ((d - 2) & 0xFF))
                offs.push_back(u16(o + 5));   // ... before it
        }
        const ByteView there = stored_bytes(m, sit->second);
        if (of_texts(there)) continue;   // (a segment of texts: nothing in it is code)
        // mov r, off / mov r2, seg, the two pushed after: unoptimized C's address of a callback (SUWIN's 1:088E and 1:0F56 give Windows 1:180C and
        // 1:1414, which begin `mov ax, ss` and were the tails of the functions before them). A number before a selector may be any number: only one
        // where a function has ended and another begins.
        const auto loads = [&](std::int64_t at) { return at >= 0 && at + 3 <= n && (b(at) & 0xF8) == 0xB8; };
        const auto begins = [&](std::int64_t v) {
            static constexpr std::uint8_t kStackIsData[5] = {0x8C, 0xD0, 0x55, 0x8B, 0xEC};
            if (v <= 0 || v >= static_cast<std::int64_t>(there.size()) || !(is_prologue(there, v) || bytes_at(there, v, kStackIsData, 5))) return false;
            const auto at = [&](std::int64_t k) -> int { return k >= 0 ? there[static_cast<std::size_t>(k)] : -1; };
            std::int64_t end = v;
            while (end > 0 && v - end < 16 && (at(end - 1) == 0x90 || at(end - 1) == 0xCC)) --end;
            return at(end - 1) == 0xCB || at(end - 1) == 0xC3 || at(end - 3) == 0xCA || at(end - 3) == 0xC2;
        };
        if (loads(o - 1)) {
            if (loads(o - 4) && begins(u16(o - 3))) called.push_back(u16(o - 3));
            if (loads(o + 2) && begins(u16(o + 3))) called.push_back(u16(o + 3));
        }
        for (std::int64_t v : offs)
            if (!text_at(there, v)) called.push_back(v);
        for (std::int64_t v : called)
            if (0 <= v && v < static_cast<std::int64_t>(sit->second.length)) out.insert({internal->segment, static_cast<std::uint32_t>(v)});
    }
    return out;
}

// Places in the module's code segments that a data segment keeps a far pointer to: a whole one, or the offset the linker wrote and the selector the loader
// does (SYSDETMG's DS:6394, seven functions with no frame that nothing else names). Not seen, such a function was the tail of the one before it, and its
// offset in the table stayed the original's after it had moved: the call through the table went somewhere else. A word before a selector may be any
// number, so only what follows a function's end and returns far.
std::set<SegOff> data_pointer_targets(const formats::ne::Module& m, const Segment& s, ByteView data, const std::map<std::uint16_t, Segment>& segs,
                                      const std::map<std::uint16_t, std::unique_ptr<Code16>>& codes) {
    std::set<SegOff> out;
    const std::vector<formats::ne::Relocation> relocations = m.relocations(s);
    const std::vector<decompile::data::RelocationPlace> places = decompile::data::places(relocations, data);
    std::set<std::int64_t> fixed;
    for (const decompile::data::RelocationPlace& place : places) fixed.insert(place.offset);
    for (const decompile::data::RelocationPlace& place : places) {
        const auto* internal = std::get_if<formats::ne::InternalRef>(&relocations[place.record].target);
        if (!internal || internal->segment == 0xFF) continue;
        const auto code = codes.find(internal->segment);
        const auto to = segs.find(internal->segment);
        if (code == codes.end() || to == segs.end()) continue;
        std::int64_t v = -1;
        if (place.source == 3) v = internal->entry;
        else if (place.source == 2 && place.offset >= 2 && !fixed.contains(place.offset - 2)) v = word_at(data, place.offset - 2);
        const ByteView there = stored_bytes(m, to->second);
        if (v <= 0 || v >= static_cast<std::int64_t>(there.size()) || of_texts(there) || text_at(there, v)) continue;
        const auto b = [&](std::int64_t at) -> int { return at >= 0 ? there[static_cast<std::size_t>(at)] : -1; };
        std::int64_t end = v;
        while (end > 0 && v - end < 16 && (b(end - 1) == 0x90 || b(end - 1) == 0xCC)) --end;   // (what fills up to it)
        const bool ends = b(end - 1) == 0xCB || b(end - 1) == 0xC3 || b(end - 3) == 0xCA || b(end - 3) == 0xC2;
        if (ends && returns(*code->second, v, 600).kind == Distance::Far) out.insert({internal->segment, static_cast<std::uint32_t>(v)});
    }
    return out;
}

// Is the code at `at` Windows 1.x's frame helper, and how does it return for the function that called it? It takes its return address off
// the stack and reads the two bytes there (`pop bx / mov dx, cs:[bx] / inc bx / inc bx`, after `mov ax, ds / nop`), and in the end removes
// the arguments and returns (`add sp, cx`, then `retf` or `ret` a few bytes on).
std::optional<Distance> frame_helper_return(ByteView bytes, std::int64_t at) {
    static constexpr std::uint8_t kReads[] = {0x5B, 0x2E, 0x8B, 0x17, 0x43, 0x43};
    const auto has = [&](std::int64_t p, std::span<const std::uint8_t> want) {
        if (p < 0 || p + static_cast<std::int64_t>(want.size()) > static_cast<std::int64_t>(bytes.size())) return false;
        return std::equal(want.begin(), want.end(), bytes.begin() + static_cast<std::ptrdiff_t>(p));
    };
    static constexpr std::uint8_t kSavesDs[] = {0x8C, 0xD8, 0x90};
    if (has(at, kSavesDs)) at += 3;
    // (the near one, USER's 1:885C, makes the frame between: `pop bx / push bp / mov bp, sp / mov dx, cs:[bx] / inc bx / inc bx`, and
    // returns `add sp, cx / jmp bx`)
    static constexpr std::uint8_t kReadsNear[] = {0x5B, 0x55, 0x8B, 0xEC, 0x2E, 0x8B, 0x17, 0x43, 0x43};
    if (has(at, kReadsNear)) {
        at += 3;
    } else if (!has(at, kReads)) {
        return std::nullopt;
    }
    const std::int64_t end = std::min<std::int64_t>(at + 0x60, static_cast<std::int64_t>(bytes.size()) - 1);
    for (std::int64_t p = at + 6; p + 1 < end; ++p) {
        if (bytes[static_cast<std::size_t>(p)] != 0x03 || bytes[static_cast<std::size_t>(p) + 1] != 0xE1) continue;   // add sp, cx
        for (std::int64_t q = p + 2; q <= std::min(p + 5, end); ++q) {
            if (bytes[static_cast<std::size_t>(q)] == 0xCB) return Distance::Far;
            if (bytes[static_cast<std::size_t>(q)] == 0xC3) return Distance::Near;
            if (bytes[static_cast<std::size_t>(q)] == 0xFF && q + 1 <= end && bytes[static_cast<std::size_t>(q) + 1] == 0xE3) return Distance::Near;   // jmp bx
        }
        return std::nullopt;
    }
    return std::nullopt;
}

}  // namespace

bool is_frame_helper(ByteView code, std::int64_t at) { return frame_helper_return(code, at).has_value(); }

std::vector<std::int64_t> frame_helper_calls(ByteView code) {
    std::vector<std::int64_t> out;
    std::map<std::int64_t, bool> helper;   // target -> is the helper (asked once)
    const std::int64_t n = static_cast<std::int64_t>(code.size());
    for (std::int64_t p = 0; p + 5 <= n; ++p) {
        if (code[static_cast<std::size_t>(p)] != 0xE8) continue;
        const std::int64_t target = (p + 3 + static_cast<std::int16_t>(code[static_cast<std::size_t>(p) + 1] | (code[static_cast<std::size_t>(p) + 2] << 8))) & 0xFFFF;
        auto [it, fresh] = helper.try_emplace(target, false);
        if (fresh) it->second = frame_helper_return(code, target).has_value();
        if (it->second) {
            out.push_back(p);
            p += 4;
        }
    }
    return out;
}

bool is_stack_probe(ByteView code, std::int64_t at) {
    static constexpr std::uint8_t kHead[] = {0x5B, 0x5A, 0x40, 0x24, 0xFE, 0x2B, 0xC4, 0x73};   // pop bx / pop dx / inc ax / and al, FEh / sub ax, sp / jae
    static constexpr std::uint8_t kEnd[] = {0x8B, 0xE0, 0x52, 0x53, 0xCB};                      // mov sp, ax / push dx / push bx / retf
    constexpr std::size_t kLongest = 48;
    if (at < 0 || static_cast<std::size_t>(at) + sizeof kHead > code.size()) return false;
    const ByteView probe = code.subspan(static_cast<std::size_t>(at), std::min(kLongest, code.size() - static_cast<std::size_t>(at)));
    return std::equal(std::begin(kHead), std::end(kHead), probe.begin()) &&
           std::search(probe.begin(), probe.end(), std::begin(kEnd), std::end(kEnd)) != probe.end();
}

bool is_setjmp(ByteView code, std::int64_t at) {
    if (at < 0 || static_cast<std::size_t>(at) >= code.size()) return false;
    ByteView rest = code.subspan(static_cast<std::size_t>(at));
    const auto takes = [&](std::initializer_list<std::uint8_t> bytes) {
        if (rest.size() < bytes.size() || !std::equal(bytes.begin(), bytes.end(), rest.begin())) return false;
        rest = rest.subspan(bytes.size());
        return true;
    };
    takes({0x45});                                                                    // inc bp, in a far function for Windows
    if (!takes({0x8B, 0xC5, 0x8B, 0xEC})) return false;                               // mov ax, bp / mov bp, sp
    const bool far_data = takes({0x8C, 0xDA});                                        // mov dx, ds
    if (!takes({static_cast<std::uint8_t>(far_data ? 0xC5 : 0x8B), 0x5E})) return false;   // lds bx or mov bx, [bp + ...
    if (!takes({0x02}) && !takes({0x04})) return false;                               // ... 2 or 4], near or far
    return takes({0x89, 0x07, 0x89, 0x7F, 0x02, 0x89, 0x77, 0x04, 0x89, 0x67, 0x06}); // [bx] = ax, di, si, sp
}

void stack_probe_calls_as_sub(Bytes& code, const std::function<ByteView(std::uint16_t)>& segment) {
    constexpr std::size_t kLength = 8;   // mov ax, imm16 / call far
    for (std::size_t p = 0; p + kLength <= code.size(); ++p) {
        if (code[p] != 0xB8 || code[p + 3] != 0x9A) continue;
        const auto word = [&](std::size_t k) { return static_cast<std::uint16_t>(code[k] | (code[k + 1] << 8)); };
        if (!is_stack_probe(segment(word(p + 6)), word(p + 4))) continue;
        const std::uint32_t room = (word(p + 1) + 1u) & 0xFFFEu;
        const std::uint8_t sub_sp[kLength] = {0x81, 0xEC, static_cast<std::uint8_t>(room & 0xFF), static_cast<std::uint8_t>(room >> 8), 0x33, 0xC0, 0x90, 0x90};
        std::copy(std::begin(sub_sp), std::end(sub_sp), code.begin() + static_cast<std::ptrdiff_t>(p));
        p += kLength - 1;
    }
}

void dos_call_as_interrupt(Bytes& code, std::int64_t at) {
    constexpr std::uint8_t kInterrupt[] = {0xCD, 0x21, 0x90, 0x90, 0x90};   // int 21h / nop x 3, as long as the call
    const std::size_t from = static_cast<std::size_t>(at);
    if (at < 0 || from + std::size(kInterrupt) > code.size() || code[from] != 0x9A) return;
    std::copy(std::begin(kInterrupt), std::end(kInterrupt), code.begin() + at);
}

bool framed_by_windows_prologue(ByteView original, std::int64_t off) {
    const std::int64_t n = static_cast<std::int64_t>(original.size());
    if (off < 0 || off + 5 > n || original[static_cast<std::size_t>(off)] != 0xE8) return false;
    const auto at = static_cast<std::size_t>(off);
    const std::int64_t helper = (off + 3 + static_cast<std::int16_t>(original[at + 1] | (original[at + 2] << 8))) & 0xFFFF;
    if (helper + 3 > n || frame_helper_return(original, helper) != Distance::Far) return false;
    const auto h = static_cast<std::size_t>(helper);
    return (original[h] == 0x8C && original[h + 1] == 0xD8 && original[h + 2] == 0x90) || (original[h] == 0x1E && original[h + 1] == 0x58 && original[h + 2] == 0x90);
}

void frame_helper_calls_as_enter(Bytes& code) {
    for (const std::int64_t p : frame_helper_calls(code)) {
        const std::size_t at = static_cast<std::size_t>(p);
        // DS (the far helper's), the locals, SI, DI, the argument count, the return into the helper
        const std::int64_t helper = (p + 3 + static_cast<std::int16_t>(code[at + 1] | (code[at + 2] << 8))) & 0xFFFF;
        const bool near_helper = frame_helper_return(code, helper) == Distance::Near && code[static_cast<std::size_t>(helper)] == 0x5B;
        const std::uint32_t below = (near_helper ? 0u : 2u) + 2u * code[at + 3] + 8u;
        code[at] = 0xC8;   // enter below, 0
        code[at + 1] = static_cast<std::uint8_t>(below & 0xFF);
        code[at + 2] = static_cast<std::uint8_t>(below >> 8);
        code[at + 3] = 0x00;
        code[at + 4] = 0x90;   // nop
    }
}

std::vector<std::int64_t> prologues_after_ends(const Code16& code) {
    std::vector<std::int64_t> out;
    std::int64_t at = 0;
    const std::int64_t n = code.size();
    const ByteView bytes = code.bytes();
    while (at < n) {
        const Insn* ins = code.one(at);
        if (!ins) {
            at += 1;
            continue;
        }
        at += ins->size;
        if (ends_function(ins->mn)) {
            std::int64_t p = at;
            while (p < n && (bytes[static_cast<std::size_t>(p)] == 0x00 || bytes[static_cast<std::size_t>(p)] == 0x90 || bytes[static_cast<std::size_t>(p)] == 0xCC)) ++p;
            if (p < n && is_prologue(bytes, p)) out.push_back(p);
        }
    }
    return out;
}

// Whether an instruction takes something off the stack, or moves SP in another way than by a push.
static bool moves_stack(const Insn& i) {
    if (i.mn.starts_with("pop") || eq_any(i.mn, {"leave", "enter"})) return true;
    if (eq_any(i.mn, {"push", "cmp", "test"})) return false;
    return i.op_str == "sp" || i.op_str == "esp" || i.op_str.starts_with("sp,") || i.op_str.starts_with("esp,") || (i.mn == "xchg" && i.op_str.ends_with(", sp"));
}

// Whether what was pushed just before `at` is an argument: nothing that leaves the code's line or takes from the stack comes between it and a far
// call -- other arguments are worked out there, with any arithmetic (PIFMGR's 2:55E2 pushes a window's style, 5000h, and divides before the call;
// rebuilt below 5000h, where a `ret 2` stood, it was read as removing two bytes of its four) --, or a call
// within the segment (`push cs / call`: SYSDETMG's 5:3534 pushes a text's place, 4862h, for its 5:41B2; what lies there of its own segment ends in a
// `retf 0Ch`, and its own `retf 12h` was never read). A short jump forward to the call is gone along: two arms push a different number each for
// one call (USER's 19:0C28: `push 200Fh / jmp / .. / push E00Fh / lcall`; at 200Fh, inside an instruction, a `ret 2` is met: its own is `ret 4`).
// (`value`, the number pushed: the place just after that jump is where the code jumped to comes back -- USER's 4:4B80)
static bool pushed_for_a_call(const Code16& code, std::int64_t at, std::int64_t value) {
    bool cs = false;   // (CS was pushed last)
    bool jumped = false;
    for (int n = 0; n < 64; ++n) {
        const Insn* i = code.one(at);
        if (i == nullptr) return false;
        if (i->mn == "lcall" || (i->mn == "call" && cs)) return true;
        if (i->mn == "jmp" && i->size == 2 && !jumped) {
            const std::int64_t to = number_of(i->op_str).value_or(-1);
            if (to <= at || to - at > 0x40 || value == i->end()) return false;
            jumped = true;
            at = to;
            continue;
        }
        if (jumped && i->mn == "push" && i->op_str == "bp") return false;   // (a function's start: the worker of a stub)
        cs = i->mn == "push" && i->op_str == "cs";
        if (i->mn.starts_with("j") || i->mn.starts_with("loop") || i->mn == "call" || i->mn == "ljmp" || i->mn == "lret" || i->mn == "hlt" || ends_function(i->mn) || moves_stack(*i)) return false;
        at = i->end();
    }
    return false;
}

// How the function at `off` returns: read from the function's own first return instruction: `retf` is a far function,
// `ret` a near one, and the operand is what it removes. That is the function's own statement of how it must be called;
// where it was found (entry table, a relocation, a near call) only says how SOMEONE calls it. No kind when no return is
// met within `limit` instructions.
Return returns(const Code16& code, std::int64_t off, std::int64_t limit, std::optional<Distance> want) {
    const std::int64_t len = code.size();
    const ByteView bytes = code.bytes();
    // Windows 1.x's frame helper (USER's and GDI's FARFRAME): a function starts `call helper` with two bytes after the call -- the words of
    // locals, the words of arguments -- and its own `ret` goes back into the helper, which removes the arguments and returns for it
    // (`add sp, cx / push es / push bx / retf`). GetDC is `call FARFRAME / db 0, 1`: far, two bytes.
    // (met anywhere on the way, not only first: ClientToScreen and ScreenToClient share one body, each entry a few instructions that jump to
    // its `call helper` -- read past the call, the body's own `ret` into the helper made them near functions of unknown size)
    std::map<std::int64_t, std::optional<Distance>> helpers;   // target of a near call -> how the helper there returns, if it is one
    const auto through_helper = [&](std::int64_t at) -> std::optional<Return> {
        if (!(0 <= at && at + 5 <= len) || bytes[static_cast<std::size_t>(at)] != 0xE8) return std::nullopt;
        const std::int64_t helper = (at + 3 + static_cast<std::int16_t>(bytes[static_cast<std::size_t>(at) + 1] | (bytes[static_cast<std::size_t>(at) + 2] << 8))) & 0xFFFF;
        auto [it, fresh] = helpers.try_emplace(helper);
        if (fresh) it->second = frame_helper_return(bytes, helper);
        if (!it->second) return std::nullopt;
        return Return{*it->second, 2 * static_cast<std::int64_t>(bytes[static_cast<std::size_t>(at) + 4])};
    };
    if (const std::optional<Return> framed = through_helper(off); framed && (!want || framed->kind == want)) return *framed;
    // The code is followed, not read straight down: functions share epilogues (Windows exports beside each other jump
    // into one `retf 8` that may lie BEFORE them), and straight down from a jump is often someone else's code and
    // someone else's return. The nearest return by the paths the function takes is its own.
    // (one instruction at a time, every path abreast: the return fewest instructions away)
    // (`owed`: a return address of its own is on the stack on this path, so the next return goes there and is not the function's. USER's 3:8275
    // pushes 82E7h, then the window procedure's address, and `retf`s to the procedure; at 82E7h is its own `retf 0Eh`)
    struct Path {
        std::int64_t at;
        bool owed;
        auto operator<=>(const Path&) const = default;
    };
    std::deque<Path> work{{off, false}};
    std::set<Path> seen;
    std::int64_t n = 0;
    while (!work.empty() && n < limit) {
        const auto [at, already_owed] = work.front();
        work.pop_front();
        bool owed = already_owed;
        if (!(0 <= at && at < len) || !seen.insert({at, owed}).second) continue;
        const Insn* insp = code.one(at);
        if (!insp) continue;
        const Insn& ins = *insp;
        ++n;
        if (const std::optional<Return> framed = through_helper(at)) {
            if (!want || framed->kind == want) return *framed;
            continue;
        }
        if (ins.mn == "ret" || ins.mn == "retf" || ins.mn == "lret") {
            if (owed) continue;
            const Distance kind = ins.mn == "ret" ? Distance::Near : Distance::Far;
            const std::int64_t pop = ins.op_str.empty() ? 0 : number_of(ins.op_str).value_or(0);
            if ((pop & 1) || pop > 0x7E) continue;   // (no function removes an odd count or so many: bytes that are not code, decoded)
            if (!want || kind == *want) return {kind, pop};
            continue;
        }
        if (ins.mn == "call" || ins.mn == "lcall") owed = false;   // (a call took it: a procedure passed on, GDI's 1:9710 and NETDI's 35:0446)
        std::optional<std::int64_t> target;
        if (ins.op_str.size() > 2 && ins.op_str.starts_with("0x") &&
            std::all_of(ins.op_str.begin() + 2, ins.op_str.end(), [](unsigned char c) { return std::isalnum(c) != 0; }))
            target = number_of(ins.op_str);
        else if (!ins.op_str.empty() && std::all_of(ins.op_str.begin(), ins.op_str.end(), [](unsigned char c) { return std::isdigit(c) != 0; }))
            target = number_of(ins.op_str);   // (below 10 the decoder writes the place in decimal: `jmp 8`)
        if (ins.mn == "push" && target && off < *target && *target < len && !pushed_for_a_call(code, ins.address + ins.size, *target)) {
            // a return address it pushes -- the stubs push the place of a `retf N` (KRNL386's LoadResource: push 13Dh ...
            // jmp worker; at 13Dh, retf 4) -- only when a return is what is there: a constant pushed as an argument is not
            // one (USER sub_24_00F6's `push 98Bh` was followed into the function after it, to a `ret 0EEBh` in its bytes,
            // and the dialog builder was called with two words fewer than it takes)
            // (nor is one a far call takes right after: SETUPX's 3:056C pushes a text's place, 1130h, for lstrlen, and what lies at 1130h
            // of its own segment ends in a plain `ret` -- its `ret 4` was never read, and its callers' stack came back wrong)
            // (or a few straight instructions before it: GetMessage's is `mov ax, -1` / `retf 0Ah`; or a shared tail with
            // a frame of its own: GetWindowText pushes AB36h, `push bp / mov bp, sp ...`, which ends in its `retf 8`)
            if (is_prologue(bytes, *target)) work.push_back({*target, false}), owed = true;
            const std::vector<Insn> there = code.decode(*target, *target + 24, false, 8);
            // (code of its own just past a jump over it, a little longer: USER's 4:4B80 pushes 4B9Dh, does its work and jumps past `xor ax, ax / cmp dx, 0 /
            // jl / inc ax / pop ds / leave / retf 8`. Not read, it took nothing, and its callers' C gave it one word of four)
            const bool jumped_over = *target > ins.address + ins.size && *target - ins.address < 0x40 && bytes[static_cast<std::size_t>(*target) - 2] == 0xEB &&
                                     static_cast<std::int8_t>(bytes[static_cast<std::size_t>(*target) - 1]) > 0;
            int k = jumped_over ? -4 : 0;
            for (const Insn& t : there) {
                if (t.mn == "ret" || t.mn == "retf") {
                    work.push_back({*target, false});
                    owed = true;
                    break;
                }
                if (t.mn == "pop") continue;   // (the registers it saved, taken back first)
                if (k >= 2 || (t.mn.starts_with("j") && (!jumped_over || t.mn == "jmp")) || t.mn == "call" || t.mn == "lcall") break;
                ++k;
            }
        }
        if (ins.mn == "jmp") {
            if (target) work.push_back({*target, owed});   // (through a table or register: not followed)
            continue;
        }
        if (ins.mn == "ljmp" || ins.mn == "iret") continue;   // (a far jump leaves: what is after it is someone else's)
        if ((ins.mn.starts_with("j") || eq_any(ins.mn, {"loop", "loope", "loopne", "jcxz"})) && target) work.push_back({*target, owed});
        work.push_back({ins.address + ins.size, owed});
    }
    return {std::nullopt, -1};
}

// The far functions near entry stubs name: `lea r16, [f]` and a jump to a helper that makes the near return address far (`pop r / push cs /
// push r / jmp ...`): f is a far function of the segment, called near through the stub (Windows 1.01 USER's 1:8793 for 1:4324).
static std::vector<std::int64_t> near_entry_stub_targets(ByteView code) {
    std::vector<std::int64_t> out;
    const std::int64_t n = static_cast<std::int64_t>(code.size());
    const auto u8 = [&](std::int64_t p) { return code[static_cast<std::size_t>(p)]; };
    for (std::int64_t p = 0; p + 6 <= n; ++p) {
        if (u8(p) != 0x8D || (u8(p + 1) & 0xC7) != 0x06) continue;   // lea r16, [disp16]
        std::int64_t helper;
        if (u8(p + 4) == 0xEB) helper = (p + 6 + static_cast<std::int8_t>(u8(p + 5))) & 0xFFFF;
        else if (p + 7 <= n && u8(p + 4) == 0xE9) helper = (p + 7 + static_cast<std::int16_t>(u8(p + 5) | (u8(p + 6) << 8))) & 0xFFFF;
        else continue;
        if (helper + 3 > n) continue;
        const std::uint8_t pop = u8(helper);
        if (pop < 0x58 || pop > 0x5F || u8(helper + 1) != 0x0E || u8(helper + 2) != pop - 8) continue;   // pop r / push cs / push r
        const std::int64_t target = u8(p + 2) | (u8(p + 3) << 8);
        if (target < n) out.push_back(target);
    }
    return out;
}

// SETUPX's decompressor keeps which of two routines it calls in DS:9A44 and DS:9A46, by numbers: not seen, 28:0234 and 28:04C2 were the tails of the functions
// before them, and the others' numbers went to whatever had their old places (a buffer's size was made of the length of a match: 16 MB).
std::set<std::pair<std::uint16_t, std::uint16_t>> near_pointer_targets(ByteView code) {
    std::set<std::uint16_t> called;
    const std::int64_t n = static_cast<std::int64_t>(code.size());
    const auto b = [&](std::int64_t at) -> int { return at >= 0 && at < n ? code[static_cast<std::size_t>(at)] : -1; };
    for (std::int64_t i = 0; i + 4 <= n; ++i)
        if (b(i) == 0xFF && b(i + 1) == 0x16) called.insert(static_cast<std::uint16_t>(word_at(code, i + 2)));   // call word [disp16]
    std::set<std::pair<std::uint16_t, std::uint16_t>> out;
    if (called.empty()) return out;
    for (std::int64_t i = 0; i + 6 <= n; ++i) {
        if (b(i) != 0xC7 || b(i + 1) != 0x06) continue;   // mov word [disp16], imm16
        const std::uint16_t word = static_cast<std::uint16_t>(word_at(code, i + 2));
        const std::int64_t to = word_at(code, i + 4);
        if (!called.contains(word) || to < 0x10 || to >= n) continue;
        std::int64_t end = to;
        while (end > 0 && to - end < 16 && (b(end - 1) == 0x90 || b(end - 1) == 0xCC)) --end;   // (what fills up to it)
        if (b(end - 1) == 0xCB || b(end - 1) == 0xC3 || b(end - 3) == 0xCA || b(end - 3) == 0xC2 || (b(end - 2) == 0xFF && b(end - 1) >= 0xE0 && b(end - 1) <= 0xE7) ||
            b(end - 2) == 0xEB || b(end - 3) == 0xE9)   // (after a return or a jump: KEYBOARD's 9:0214 follows a `jmp short`)
            out.emplace(word, static_cast<std::uint16_t>(to));
    }
    return out;
}

// Every function start that can be established.
std::vector<Segment> segments_read(const formats::ne::Module& m) {
    std::vector<Segment> out = m.segments();
    for (Segment& s : out)
        if (!s.is_data() && s.file_offset != 0 && of_texts(stored_bytes(m, s))) s.flags |= formats::ne::kSegmentData;
    return out;
}

std::map<SegOff, Distance> find_functions(const formats::ne::Module& m) {
    const std::vector<Segment> seglist = segments_read(m);
    std::map<std::uint16_t, Segment> segs;
    for (const Segment& s : seglist) segs[s.index] = s;
    auto is_code = [&](std::uint32_t idx) {
        const auto it = segs.find(static_cast<std::uint16_t>(idx));
        return it != segs.end() && !it->second.is_data();
    };
    std::map<SegOff, Distance> out;
    for (const formats::ne::Entry& e : m.entries())
        if (e.kind != formats::ne::Entry::Kind::Unused && is_code(e.segment)) out[SegOff{e.segment, e.offset}] = Distance::Far;
    // the module's entry point (a library's LibEntry: what Windows runs when it loads it -- it makes the local heap and
    // sets the module up) is a function, called far by the loader
    const std::uint32_t cs = m.header().cs_ip >> 16, ip = m.header().cs_ip & 0xFFFF;
    if (cs != 0 && is_code(cs)) out[SegOff{cs, ip}] = Distance::Far;
    std::set<std::uint32_t> used;   // (segments some export starts in: below)
    for (const auto& [place, how] : out) used.insert(place.seg);
    std::map<std::uint16_t, std::unique_ptr<Code16>> codes;
    for (const Segment& s : seglist) {
        if (s.is_data()) continue;
        for (const formats::ne::Relocation& r : m.relocations(s)) {
            const auto* internal = std::get_if<formats::ne::InternalRef>(&r.target);
            if (internal && internal->segment != 0xFF && is_code(internal->segment) && r.source == 3)
                out.try_emplace(SegOff{internal->segment, internal->entry}, Distance::Far);
            // (the offset alone, its selector a fix-up of its own: how our build of NETDI gives Windows a dialog's procedure. A place in code may be a table or a text as
            // well: a function where one begins)
            if (internal && internal->segment != 0xFF && is_code(internal->segment) && r.source == 5) {
                const Segment& there = segs.at(internal->segment);
                if (const ByteView bytes = stored_bytes(m, there); is_prologue(bytes, internal->entry) && !of_texts(bytes))
                    out.try_emplace(SegOff{internal->segment, internal->entry}, returns(Code16(loaded_bytes(m, there)), internal->entry, 600).kind.value_or(Distance::Far));
            }
        }
        const ByteView stored = stored_bytes(m, s);
        for (std::int64_t off : near_call_targets(stored)) out.try_emplace(SegOff{s.index, static_cast<std::uint32_t>(off)}, Distance::Near);
        for (const SegOff& place : far_pointer_targets(m, s, stored, segs)) out.try_emplace(place, Distance::Far);
        for (std::int64_t off : near_entry_stub_targets(stored)) out.try_emplace(SegOff{s.index, static_cast<std::uint32_t>(off)}, Distance::Far);
        for (const auto& [word, off] : near_pointer_targets(stored)) out.try_emplace(SegOff{s.index, off}, Distance::Near);
        // a function nothing visibly reaches (through a table, a pointer computed or kept in data): its entry sequence
        // right after another function's end. Taken for that one's tail, it was erased with it when that one was rebuilt
        // from C (USER had 95)
        auto& slot = codes[s.index];
        slot = std::make_unique<Code16>(loaded_bytes(m, s));
        for (std::int64_t off : prologues_after_ends(*slot)) {
            const Return how = returns(*slot, off, 600);
            out.try_emplace(SegOff{s.index, static_cast<std::uint32_t>(off)}, how.kind.value_or(Distance::Far));
        }
    }
    for (const Segment& s : seglist)
        if (s.is_data() && s.file_offset != 0)
            for (const SegOff& place : data_pointer_targets(m, s, stored_bytes(m, s), segs, codes)) out.try_emplace(place, Distance::Far);
    // a code segment nothing above names a function in (reached by its number from outside, or dead) still is one of the
    // module's segments: what it holds starts at 0 -- far or near as how it is reached says (a far fix-up, a near call:
    // above), else as its own return says.
    // (SUWIN's 7:0000 is a near helper -- `ret`, called `call 0` -- and taken for far, its C caller called it far and lost
    // a word to the stack on every call: ten in a loop, then a `retf` into nothing, Illegal Instruction)
    for (const Segment& s : seglist) {
        if (!s.is_data() && s.length != 0 && !used.count(s.index) && !out.contains(SegOff{s.index, 0})) {
            out[SegOff{s.index, 0}] = returns(Code16(loaded_bytes(m, s)), 0, 600).kind.value_or(Distance::Far);
        }
    }
    // what the code calls, followed from every start known -- one call is enough when it is in code that is followed (a
    // stray E8 in data is not)
    std::set<SegOff> done;
    for (;;) {
        std::vector<SegOff> fresh;
        for (const auto& [place, how] : out)
            if (!done.count(place) && codes.count(static_cast<std::uint16_t>(place.seg))) fresh.push_back(place);
        if (fresh.empty()) break;
        for (const SegOff& k : fresh) {
            done.insert(k);
            for (std::int64_t t : calls_followed(*codes.at(static_cast<std::uint16_t>(k.seg)), k.off))
                out.try_emplace(SegOff{k.seg, static_cast<std::uint32_t>(t)}, Distance::Near);
        }
    }
    return out;
}

// The guard: entry sequences after an end that are not among `known` -- functions the description does not have, so
// that the build would take them for the tail of the function before.
std::vector<SegOff> hidden_functions(const formats::ne::Module& m, const std::set<SegOff>& known) {
    std::vector<SegOff> out;
    for (const Segment& s : segments_read(m)) {
        if (s.is_data() || s.file_offset == 0) continue;
        const ByteView stored = stored_bytes(m, s);
        const Code16 code{Bytes(stored.begin(), stored.end())};
        for (std::int64_t o : prologues_after_ends(code))
            if (!known.contains(SegOff{s.index, static_cast<std::uint32_t>(o)})) out.push_back({s.index, static_cast<std::uint32_t>(o)});
    }
    return out;
}

}  // namespace cb::decompile::describe
