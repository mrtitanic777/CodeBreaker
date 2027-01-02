// verify/lanes/win64.cpp -- see win64.hpp.
#include "verify/lanes/win64.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <format>
#include <functional>
#include <set>
#include <unordered_map>

#include "core/crypto.hpp"
#include "core/error.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/sys.hpp"
#include "core/text.hpp"
#include "core/tools.hpp"
#include "core/core16_types.hpp"
#include "emulate/unicorn_uc.hpp"
#include "formats/pe.hpp"
#include "formats/pe_x64_arguments.hpp"
#include "formats/pe_x64_flow.hpp"
#include "jobs/workers.hpp"
#include "platforms/decoder.hpp"

namespace stdfs = std::filesystem;

namespace cb::verify::lanes {

namespace {

constexpr std::uint64_t kPage = 0x1000;
std::uint64_t page_down(std::uint64_t a) { return a & ~(kPage - 1); }
std::uint64_t page_up(std::uint64_t a) { return (a + kPage - 1) & ~(kPage - 1); }

// RBX, RBP, RSI, RDI, R12-R15 at entry: a function that hands one back changed is caught though nothing here keeps a value there.
struct Saved {
    const char* name;
    std::uint64_t sentinel;
};
constexpr Saved kSaved[] = {{"RBX", 0xB0B0B0B0B0B0B0B0}, {"RBP", 0xBDBDBDBDBDBDBDBD}, {"RSI", 0x5151515151515151}, {"RDI", 0xD1D1D1D1D1D1D1D1},
                            {"R12", 0x1212121212121212}, {"R13", 0x1313131313131313}, {"R14", 0x1414141414141414}, {"R15", 0x1515151515151515}};
constexpr const char* kArgRegisters[] = {"RCX", "RDX", "R8", "R9"};
constexpr const char* kFloatRegisters[] = {"XMM0", "XMM1", "XMM2", "XMM3", "XMM4", "XMM5", "XMM6", "XMM7"};

using formats::pe_x64_arguments::Convention;

// How a function is called: what its own convention says.
struct Called {
    Convention convention = Convention::Windows;
    bool pair = false;                       // its result is RAX and RDX
    std::span<const std::string_view> registers() const { return formats::pe_x64_arguments::integer_registers(convention); }
    // Where the first argument would be if each had its place on the stack, from RSP at the entry: the first that is there stands after those in registers.
    std::int64_t args_at() const { return convention == Convention::SystemV ? 8 - 48 : 8; }
    std::int64_t on_stack() const { return args_at() + 8 * static_cast<std::int64_t>(registers().size()); }
    // Whether it gives the register back as it was.
    bool saves(std::string_view name) const { return convention == Convention::Windows || (name != "RSI" && name != "RDI"); }
};

// The function at `entry`, of either image.
Called called(const Win64Lane::Context& context, std::uint64_t entry) {
    const auto original = context.originals.find(entry);
    const auto known = context.arguments.find(original != context.originals.end() ? original->second : entry);
    return known == context.arguments.end() ? Called{} : Called{known->second.convention, known->second.pair};
}

int reg(std::string_view name) {
    const std::optional<int> id = emulate::unicorn_uc::x86_register(name);
    if (!id) throw InternalError(std::format("win64: Unicorn has no register {}", name));
    return *id;
}

std::string vector_text(const Win64Lane::Vector& v) {
    std::string out = "args";
    for (const std::int64_t a : v.args) out += std::format(" {:x}", static_cast<std::uint64_t>(a));
    if (v.stub_ret) out += std::format(" ret {:x}", static_cast<std::uint64_t>(*v.stub_ret));
    if (v.fill == Win64Lane::Fill::Pointers) out += " pointers";
    if (v.fill == Win64Lane::Fill::Zeros) out += " zeros";
    if (v.fill == Win64Lane::Fill::Lists) out += " lists";
    if (v.fill == Win64Lane::Fill::CountedLists) out += " counted lists";
    if (v.alone) out += " alone";
    for (const auto& [turn, answer] : v.replies) out += std::format(" answer {}={:x}", turn, answer);
    for (const guided::MemInit& m : v.mem) out += std::format(" mem {:x}:{}", m.address, crypto::to_hex(m.data));
    return out;
}

// The bytes the scratch memory starts with: counting up, so a pointer argument reads something other than zeros; or each 8-byte
// word the address of the word 0x48 bytes on (round the scratch memory), so a structure's pointer leads somewhere readable.
const Bytes& scratch_bytes(Win64Lane::Fill fill) {
    static const Bytes counting = [] {
        Bytes b(Win64Lane::kScratchSize);
        for (std::size_t i = 0; i < b.size(); ++i) b[i] = static_cast<std::uint8_t>(i * 7 + 1);
        return b;
    }();
    static const Bytes linked = [] {
        Bytes b(Win64Lane::kScratchSize);
        for (std::size_t o = 0; o < b.size(); o += 8) {
            const std::uint64_t to = Win64Lane::kScratchBase + (o + 0x48) % Win64Lane::kScratchSize;
            for (int k = 0; k < 8; ++k) b[o + static_cast<std::size_t>(k)] = static_cast<std::uint8_t>(to >> (8 * k));
        }
        return b;
    }();
    // (a list as it is held: where its items are and how many, 1 to 3, the items lists themselves; `count_first` the other way round)
    const auto pairs = [](bool count_first) {
        Bytes b(Win64Lane::kScratchSize);
        for (std::size_t o = 0; o < b.size(); o += 8) {
            const bool count = (o % 16 == 0) == count_first;
            const std::uint64_t word = count ? 1 + o / 16 % 3 : Win64Lane::kScratchBase + (o / 16 * 16 + 0x150) % Win64Lane::kScratchSize;
            for (int k = 0; k < 8; ++k) b[o + static_cast<std::size_t>(k)] = static_cast<std::uint8_t>(word >> (8 * k));
        }
        return b;
    };
    static const Bytes lists = pairs(false), counted = pairs(true);
    static const Bytes zeros(Win64Lane::kScratchSize, 0);
    switch (fill) {
    case Win64Lane::Fill::Pointers: return linked;
    case Win64Lane::Fill::Zeros: return zeros;
    case Win64Lane::Fill::Lists: return lists;
    case Win64Lane::Fill::CountedLists: return counted;
    case Win64Lane::Fill::Counting: break;
    }
    return counting;
}

Bytes le64(std::uint64_t value) {
    Bytes out(8);
    for (int k = 0; k < 8; ++k) out[static_cast<std::size_t>(k)] = static_cast<std::uint8_t>(value >> (8 * k));
    return out;
}

constexpr std::uint64_t mask_of(unsigned size) { return size >= 8 ? ~std::uint64_t{0} : (std::uint64_t{1} << (8 * size)) - 1; }

void put_le64(Bytes& b, std::size_t at, std::uint64_t value) {
    for (int k = 0; k < 8; ++k) b[at + static_cast<std::size_t>(k)] = static_cast<std::uint8_t>(value >> (8 * k));
}

// The thread's and the process's environment blocks as a process's first thread has them: the block's own address, the stack's
// extent, the process's and thread's ids; the process's image.
Bytes teb_bytes() {
    Bytes b(Win64Lane::kTebSize, 0);
    put_le64(b, 0x08, Win64Lane::kStackBase + Win64Lane::kStackSize);   // StackBase
    put_le64(b, 0x10, Win64Lane::kStackBase);                           // StackLimit
    put_le64(b, 0x30, Win64Lane::kTebBase);                             // Self
    put_le64(b, 0x40, Win64Lane::kProcessId);                           // ClientId
    put_le64(b, 0x48, Win64Lane::kThreadId);
    put_le64(b, 0x60, Win64Lane::kPebBase);                             // ProcessEnvironmentBlock
    return b;
}
Bytes peb_bytes(std::uint64_t image_base) {
    Bytes b(Win64Lane::kPebSize, 0);
    put_le64(b, 0x10, image_base);   // ImageBaseAddress
    return b;
}

const std::uint8_t* first_page(const Bytes& laid_out) {
    return reinterpret_cast<const std::uint8_t*>((reinterpret_cast<std::uintptr_t>(laid_out.data()) + kPage - 1) & ~static_cast<std::uintptr_t>(kPage - 1));
}

// The image as it is loaded, its slots holding the landings of `slots` in their order.
void lay_out(Win64Lane::Image& image, const std::map<std::uint64_t, std::string>& slots) {
    const std::uint64_t size = page_up(image.end) - image.base;
    auto made = std::make_shared<Bytes>(static_cast<std::size_t>(size + kPage), std::uint8_t{0});
    std::uint8_t* const at = const_cast<std::uint8_t*>(first_page(*made));
    image.own_pages.clear();
    for (const Win64Lane::Image::Region& r : image.regions) {
        if (r.va < image.base || r.va - image.base >= size) continue;
        std::copy_n(r.bytes.begin(), static_cast<std::ptrdiff_t>(std::min<std::uint64_t>(r.bytes.size(), size - (r.va - image.base))), at + (r.va - image.base));
        if (r.writable)
            for (std::uint64_t page = page_down(r.va); page < r.va + r.bytes.size(); page += kPage) image.own_pages.insert(page);
    }
    std::uint64_t landing = Win64Lane::kLandingBase;
    for (const auto& [slot, name] : slots) {
        if (slot >= image.base && slot + 8 <= image.base + size) std::memcpy(at + (slot - image.base), &landing, 8);
        landing += 16;
    }
    image.laid_out = std::move(made);
}

// `own`: pages this run has a copy of, beside the image's.
void map_image(core16::Uc& uc, const Win64Lane::Image& image, std::set<std::uint64_t> own) {
    const std::uint8_t* const at = first_page(*image.laid_out);
    const std::uint64_t end = page_up(image.end);
    own.insert(image.own_pages.begin(), image.own_pages.end());
    for (std::uint64_t from = image.base; from < end;) {
        const bool copied = own.contains(from);
        std::uint64_t to = from + kPage;
        while (to < end && own.contains(to) == copied) to += kPage;
        if (copied || !uc.mem_map_shared(from, to - from, at + (from - image.base))) {
            uc.mem_map(from, to - from);
            uc.mem_write(from, ByteView(at + (from - image.base), static_cast<std::size_t>(to - from)));
            // (a page of the code stays one: the rebuilt image's are not where the original's are, and a write there is a fault on both sides)
            for (std::uint64_t page = from; page < to; page += kPage)
                if (!image.own_pages.contains(page)) uc.mem_read_only(page, kPage);
        }
        from = to;
    }
}

// "const char *", " LPVOID ": the type without `const`, `CONST` and the spaces round it.
std::string trimmed_type(std::string_view type) {
    std::string out;
    for (std::string_view word : text::split_ws(type))
        if (word != "const" && word != "CONST" && word != "__restrict" && word != "WINAPI") out += (out.empty() || word == "*" ? "" : " ") + std::string(word);
    while (out.find(" *") != std::string::npos) out.replace(out.find(" *"), 2, "*");
    return out;
}

// An 8-byte word of the stack (nullopt where nothing is mapped).
std::optional<std::uint64_t> read_stack(core16::Uc& uc, std::uint64_t at) {
    try {
        const Bytes b = uc.mem_read(at, 8);
        std::uint64_t v = 0;
        for (int k = 0; k < 8; ++k) v |= static_cast<std::uint64_t>(b[static_cast<std::size_t>(k)]) << (8 * k);
        return v;
    } catch (const emulate::unicorn_uc::UcFault&) {
        return std::nullopt;
    }
}

}  // namespace

// ---- what imports give back --------------------------------------------------------------------------------------------------

bool Win64Lane::is_pointer_type(std::string_view type) {
    std::string t(trimmed_type(type));
    if (t.empty()) return false;
    if (t.back() == '*') return true;
    static const std::set<std::string, std::less<>> kPointers = {
        "HANDLE", "HMODULE", "HINSTANCE", "HLOCAL", "HGLOBAL", "HWND", "HMENU", "HICON", "HCURSOR", "HBRUSH", "HDC", "HFONT", "HBITMAP",
        "HPEN", "HRGN", "HPALETTE", "HKEY", "HRSRC", "HDESK", "HWINSTA", "HMONITOR", "HACCEL", "HHOOK", "HKL", "HDWP", "FARPROC", "PVOID",
        "LPVOID", "LPCVOID", "PCVOID", "LPSTR", "LPWSTR", "LPCSTR", "LPCWSTR", "PSTR", "PWSTR", "PCSTR", "PCWSTR", "LPTSTR", "LPCTSTR",
        "PTSTR", "PCTSTR", "PBYTE", "LPBYTE", "PSLIST_ENTRY", "PSINGLE_LIST_ENTRY", "PRUNTIME_FUNCTION", "PTP_POOL", "PTP_WORK",
        "PTP_TIMER", "PTP_WAIT", "PTP_IO", "PTP_CLEANUP_GROUP", "LPTOP_LEVEL_EXCEPTION_FILTER", "PVECTORED_EXCEPTION_HANDLER", "HDEVNOTIFY",
        "HPOWERNOTIFY", "HMETAFILE", "HENHMETAFILE", "HGDIOBJ", "HCOLORSPACE", "HGLRC", "LPWCH", "LPCH", "PWCHAR", "PCHAR", "PUCHAR",
        "PULONG", "PDWORD", "LPDWORD", "PIMAGE_NT_HEADERS", "PIMAGE_NT_HEADERS64", "PPEB", "PTEB", "PLIST_ENTRY"};
    return kPointers.contains(t);
}

std::uint64_t Win64Lane::answer(const Context& context, const std::string& import, const Vector& v) {
    const std::uint64_t given = static_cast<std::uint64_t>(v.stub_ret.value_or(0));
    if (given == 0 || !context.pointer_results.contains(import)) return given;
    // (a pointer the input gives -- into the scratch memory, a repair's -- stays: it is one already)
    if (given >= kScratchBase && given < kScratchBase + kScratchSize) return given;
    return kAnswerBase;
}

// ---- the inputs ----------------------------------------------------------------------------------------------------------------

std::vector<Win64Lane::Vector> Win64Lane::vectors() {
    const auto s = [](std::uint64_t k) { return static_cast<std::int64_t>(kScratchBase + 0x1000 * k); };
    std::vector<Vector> out;
    const auto add = [&](std::vector<std::int64_t> args, std::optional<std::int64_t> ret = std::nullopt, Fill fill = Fill::Counting) {
        Vector v;
        v.args = std::move(args);
        v.args.resize(kArguments, 0);
        v.stub_ret = ret;
        v.fill = fill;
        out.push_back(std::move(v));
    };
    add({0, 0, 0, 0, 0, 0});
    add({1, 2, 3, 4, 5, 6}, 1);
    add({s(0), s(1), s(2), s(3), s(4), s(5)});
    add({s(0), 1, s(2), 0, 0, 0}, 1);
    add({-1, 0x7FFFFFFF, 0x80, 0x10, -2, 3});
    add({s(0), 0, 0, 0, 0, 0}, 0x123);
    add({0x100, s(1), 0xFFFF, s(3), 0, 1});
    add({s(0), s(1), s(2), s(3), s(4), s(5)}, 1, Fill::Pointers);
    add({s(0), 0, s(2), 2, 0, 0}, 0, Fill::Pointers);
    // structures of nulls and zero counts; imports that hand back a pointer to memory of pointers
    add({s(0), s(1), s(2), s(3), s(4), s(5)}, std::nullopt, Fill::Zeros);
    add({s(0), 1, s(2), 0, 0, 0}, 1, Fill::Zeros);
    add({s(0), s(1), s(2), s(3), 0, 0}, s(6), Fill::Pointers);
    add({s(0), s(1), s(2), s(3), s(4), s(5)}, s(6), Fill::Lists);
    add({s(0), s(1), 2, s(3), 1, s(5)}, s(6), Fill::CountedLists);
    // the function by itself: each one it calls is answered, not run, and what it is given is compared
    const std::size_t first_alone = out.size();
    add({0, 0, 0, 0, 0, 0});
    add({1, 2, 3, 4, 5, 6}, 1);
    add({s(0), s(1), s(2), s(3), s(4), s(5)});
    add({s(0), s(1), s(2), s(3), s(4), s(5)}, 1, Fill::Pointers);
    add({s(0), 1, s(2), 0, 0, 0}, -1, Fill::Zeros);
    add({s(0), 1, s(2), 3, s(4), 5}, s(6), Fill::Pointers);
    add({s(0), s(1), s(2), s(3), s(4), s(5)}, s(6), Fill::CountedLists);
    add({s(0), s(1), 2, s(3), 1, s(5)}, s(6), Fill::Lists);
    add({s(0), 2, s(2), 1, s(4), 7});
    for (std::size_t k = first_alone; k < out.size(); ++k) out[k].alone = true;
    for (int k = 0; k < 16; k += 2) out.back().replies[std::to_string(k)] = 1;   // (one call in two succeeds)
    return out;
}

std::vector<Win64Lane::Vector> Win64Lane::directed(ByteView code, std::uint64_t va, std::size_t most) {
    thread_local platforms::DecoderSet decoders;
    std::vector<std::uint64_t> seen;   // the constants, each once, in the order the code first has them
    for (const platforms::Insn& insn : decoders.get(platforms::Arch::X86, 64).disasm(code, va)) {
        if (insn.mnemonic != "cmp" && insn.mnemonic != "sub" && insn.mnemonic != "test") continue;
        const std::string_view ops = insn.op_str;
        const std::size_t comma = ops.rfind(", ");
        if (comma == std::string_view::npos) continue;
        if (ops.starts_with("rsp") || ops.starts_with("rbp")) continue;   // (the frame, not a value)
        std::string_view literal = ops.substr(comma + 2);
        const bool negative = literal.starts_with("-");
        if (negative) literal.remove_prefix(1);
        std::optional<std::uint64_t> c = literal.starts_with("0x") ? text::parse_int<std::uint64_t>(literal.substr(2), 16) : text::parse_int<std::uint64_t>(literal);
        if (!c) continue;
        const std::uint64_t value = negative ? ~*c + 1 : *c;
        if (value != 0 && value != 1 && std::ranges::find(seen, value) == seen.end()) seen.push_back(value);
    }
    std::vector<Vector> out;
    for (std::size_t k = 0; k < seen.size() && k < most; ++k) {
        const auto c = static_cast<std::int64_t>(seen[k]);
        Vector all;
        all.args.assign(kArguments, c);
        all.stub_ret = c;
        out.push_back(all);
        Vector beside;   // (pointers into the scratch memory, the constant between them)
        for (std::size_t a = 0; a < kArguments; ++a) beside.args.push_back(a % 2 == 0 ? static_cast<std::int64_t>(kScratchBase + 0x1000 * a) : c);
        beside.stub_ret = c;
        out.push_back(beside);
        all.alone = true;
        out.push_back(all);
    }
    return out;
}

guided::Input Win64Lane::to_guided(const Vector& v) {
    guided::Input g;
    for (const std::int64_t a : v.args) g.args.push_back(static_cast<std::uint64_t>(a));
    g.stub_ret = static_cast<std::uint64_t>(v.stub_ret.value_or(0));   // (zero is a value imports return too: a test of it can be turned)
    g.mem_init = v.mem;
    g.extra["fill"] = static_cast<std::int64_t>(v.fill);
    if (v.alone) g.extra["alone"] = std::int64_t{1};
    g.answers = v.replies;
    return g;
}

Win64Lane::Vector Win64Lane::from_guided(const guided::Input& g) {
    Vector v;
    for (std::size_t a = 0; a < g.args.size() && a < kMostArguments; ++a) v.args.push_back(static_cast<std::int64_t>(g.args[a]));
    v.args.resize(std::max(v.args.size(), kArguments), 0);
    if (g.stub_ret && *g.stub_ret != 0) v.stub_ret = static_cast<std::int64_t>(*g.stub_ret);
    if (g.mem_init) v.mem = *g.mem_init;
    if (const auto f = g.extra.find("fill"); f != g.extra.end())
        if (const std::int64_t* n = std::get_if<std::int64_t>(&f->second); n && *n >= 0 && *n <= static_cast<std::int64_t>(Fill::CountedLists)) v.fill = static_cast<Fill>(*n);
    v.alone = g.extra.contains("alone");
    v.replies = g.answers;
    return v;
}

std::optional<bool> Win64Lane::condition(std::string_view cc, std::uint64_t rflags, std::uint64_t rcx) {
    const bool cf = (rflags & 0x1) != 0, pf = (rflags & 0x4) != 0, zf = (rflags & 0x40) != 0, sf = (rflags & 0x80) != 0, of = (rflags & 0x800) != 0;
    if (cc == "o") return of;
    if (cc == "no") return !of;
    if (cc == "b" || cc == "c" || cc == "nae") return cf;
    if (cc == "ae" || cc == "nb" || cc == "nc") return !cf;
    if (cc == "e" || cc == "z") return zf;
    if (cc == "ne" || cc == "nz") return !zf;
    if (cc == "be" || cc == "na") return cf || zf;
    if (cc == "a" || cc == "nbe") return !cf && !zf;
    if (cc == "s") return sf;
    if (cc == "ns") return !sf;
    if (cc == "p" || cc == "pe") return pf;
    if (cc == "np" || cc == "po") return !pf;
    if (cc == "l" || cc == "nge") return sf != of;
    if (cc == "ge" || cc == "nl") return sf == of;
    if (cc == "le" || cc == "ng") return zf || sf != of;
    if (cc == "g" || cc == "nle") return !zf && sf == of;
    if (cc == "rcxz") return rcx == 0;
    if (cc == "ecxz") return (rcx & 0xFFFFFFFF) == 0;
    if (cc == "cxz") return (rcx & 0xFFFF) == 0;
    return std::nullopt;
}

namespace {

// A general register: its size in bytes and the 64-bit register it is part of (`high`: AH, BH, CH, DH -- bits 8 to 15).
struct Gpr {
    std::string_view full;
    unsigned size = 0;
    bool high = false;
};
std::optional<Gpr> gpr(std::string_view name) {
    static const std::unordered_map<std::string_view, Gpr> table = [] {
        std::unordered_map<std::string_view, Gpr> t;
        struct Legacy {
            std::string_view q, d, w, b, h;
        };
        static constexpr Legacy kLegacy[] = {{"RAX", "EAX", "AX", "AL", "AH"}, {"RBX", "EBX", "BX", "BL", "BH"}, {"RCX", "ECX", "CX", "CL", "CH"},
                                             {"RDX", "EDX", "DX", "DL", "DH"}, {"RSI", "ESI", "SI", "SIL", ""},  {"RDI", "EDI", "DI", "DIL", ""},
                                             {"RBP", "EBP", "BP", "BPL", ""},  {"RSP", "ESP", "SP", "SPL", ""}};
        for (const Legacy& l : kLegacy) {
            t[l.q] = {l.q, 8};
            t[l.d] = {l.q, 4};
            t[l.w] = {l.q, 2};
            t[l.b] = {l.q, 1};
            if (!l.h.empty()) t[l.h] = {l.q, 1, true};
        }
        static constexpr std::string_view kNumbered[][4] = {{"R8", "R8D", "R8W", "R8B"},     {"R9", "R9D", "R9W", "R9B"},     {"R10", "R10D", "R10W", "R10B"},
                                                            {"R11", "R11D", "R11W", "R11B"}, {"R12", "R12D", "R12W", "R12B"}, {"R13", "R13D", "R13W", "R13B"},
                                                            {"R14", "R14D", "R14W", "R14B"}, {"R15", "R15D", "R15W", "R15B"}};
        for (const auto& n : kNumbered) {
            t[n[0]] = {n[0], 8};
            t[n[1]] = {n[0], 4};
            t[n[2]] = {n[0], 2};
            t[n[3]] = {n[0], 1};
        }
        return t;
    }();
    const auto it = table.find(name);
    if (it == table.end()) return std::nullopt;
    return it->second;
}

// "0x2a", "42", "-0x10": the number, wrapped to 64 bits.
std::optional<std::uint64_t> number(std::string_view s) {
    const bool negative = s.starts_with("-");
    if (negative) s.remove_prefix(1);
    if (s.empty() || !std::isdigit(static_cast<unsigned char>(s.front()))) return std::nullopt;
    const std::optional<std::uint64_t> n = s.starts_with("0x") ? text::parse_int<std::uint64_t>(s.substr(2), 16) : text::parse_int<std::uint64_t>(s);
    if (!n) return std::nullopt;
    return negative ? ~*n + 1 : *n;
}

}  // namespace

std::optional<Win64Lane::Operand> Win64Lane::operand(std::string_view text) {
    text = text::trim(text, " ");
    if (text.empty()) return std::nullopt;
    Operand o;
    static constexpr std::pair<std::string_view, unsigned> kSizes[] = {{"byte ptr ", 1}, {"word ptr ", 2}, {"dword ptr ", 4}, {"qword ptr ", 8}};
    for (const auto& [prefix, size] : kSizes)
        if (text.starts_with(prefix)) {
            o.size = size;
            text.remove_prefix(prefix.size());
            break;
        }
    if (const std::size_t open = text.find('['); open != std::string_view::npos) {
        if (open != 0 || !text.ends_with("]")) return std::nullopt;   // (a segment's address, or a size this does not read)
        o.kind = Operand::Kind::Mem;
        std::string_view inner = text.substr(1, text.size() - 2);
        bool minus = false;
        while (!inner.empty()) {
            const std::size_t plus = inner.find(" + "), less = inner.find(" - ");
            const std::size_t cut = std::min(plus, less);
            const std::string_view term = text::trim(inner.substr(0, cut), " ");
            if (const std::size_t star = term.find('*'); star != std::string_view::npos) {
                const std::string r = text::upper(term.substr(0, star));
                const std::optional<std::uint64_t> scale = number(term.substr(star + 1));
                if (!gpr(r) || !scale || minus) return std::nullopt;
                o.index = r;
                o.scale = static_cast<unsigned>(*scale);
            } else if (const std::optional<std::uint64_t> n = number(term)) {
                o.imm += minus ? ~*n + 1 : *n;
            } else {
                const std::string r = text::upper(term);
                if ((r != "RIP" && !gpr(r)) || minus) return std::nullopt;
                (o.base.empty() ? o.base : o.index) = r;
            }
            if (cut == std::string_view::npos) break;
            minus = cut == less;
            inner.remove_prefix(cut + 3);
        }
        return o;
    }
    if (const std::optional<std::uint64_t> n = number(text)) {
        o.kind = Operand::Kind::Imm;
        o.imm = *n;
        return o;
    }
    const std::string r = text::upper(text);
    const std::optional<Gpr> g = gpr(r);
    if (!g) return std::nullopt;
    o.kind = Operand::Kind::Reg;
    o.reg = r;
    o.size = g->size;
    return o;
}

std::vector<std::optional<Win64Lane::Operand>> Win64Lane::operands(std::string_view op_str) {
    std::vector<std::optional<Operand>> out;
    if (text::trim(op_str, " ").empty()) return out;
    for (std::string_view part : text::split(op_str, ',')) out.push_back(operand(part));
    return out;
}

// ---- an image ------------------------------------------------------------------------------------------------------------------

Win64Lane::Image Win64Lane::read_image(const stdfs::path& path) {
    const formats::pe::Image pe = formats::pe::Image::open(path);
    if (pe.header().machine != formats::pe::kMachineX64) throw FormatError(fs::to_text(path), 0, "not an x64 module");
    Image out;
    out.base = pe.header().image_base;
    out.end = out.base + pe.optional_header().image_size;
    const ByteView file = pe.data();
    out.regions.push_back({out.base, Bytes(file.begin(), file.begin() + static_cast<std::ptrdiff_t>(std::min<std::size_t>(file.size(), pe.optional_header().headers_size))), false});
    for (const formats::pe::Section& s : pe.sections()) {
        const ByteView data = pe.section_data(s);
        out.regions.push_back({out.base + s.virtual_address, Bytes(data.begin(), data.end()), (s.characteristics & 0x80000000u) != 0});
        if ((s.characteristics & 0x80000000u) != 0 && s.virtual_size > data.size())   // (the zeros past the file's bytes are written too)
            out.regions.back().bytes.resize(s.virtual_size, 0);
    }
    for (const formats::pe::Import& i : pe.imports()) out.slots.emplace(i.slot_va, i.name);
    return out;
}

// ---- one run -------------------------------------------------------------------------------------------------------------------

namespace {

constexpr std::string_view kFault = "exception: fault";   // memory was asked for that no program has
constexpr std::size_t kMostPages = 1024;          // pages a run is given where nothing was
constexpr int kMostElsewhere = 1024;               // calls to where no code is that a run may make
constexpr std::uint64_t kLandingStep = 16;         // (lay_out's too)
constexpr std::uint8_t kLanding[] = {0x66, 0x48, 0x0F, 0x6E, 0xC0, 0xC3};   // movq xmm0, rax ; ret -- what a call answers, whichever register its result is read from

Bytes landings(std::size_t count) {
    Bytes b(static_cast<std::size_t>(page_up(std::max<std::uint64_t>(kLandingStep * count, kLandingStep))), 0xCC);
    for (std::size_t k = 0; k + kLandingStep <= b.size(); k += kLandingStep) std::copy(std::begin(kLanding), std::end(kLanding), b.begin() + static_cast<std::ptrdiff_t>(k));
    return b;
}

// A machine made ready to run `entry` on input `v`: the images, the import landings, the scratch memory as the input fills it, the
// stack as a call leaves it and the argument registers.
//
// Memory nobody mapped is there when the code reaches for it: a page is made then, filled as the scratch memory is, the same for both sides. An input's
// pointers lead somewhere this way however many of them the code follows, and a load the compiler moved, or left out because nothing used it, is no
// difference. Code is another matter: a call to where there is none is recorded and answered, as an import's is.
class Machine {
public:
    // What a run is told of: a call it made, as text (made only when it is wanted).
    using Record = std::function<void(const std::function<std::string()>&)>;

    Machine(const Win64Lane::Context& context, std::uint64_t entry, const Win64Lane::Vector& v, bool rebuilt)
        : context_(context), v_(v), entry_(entry), called_(called(context, entry)), rebuilt_(rebuilt && context.rebuilt), uc_(emulate::unicorn_uc::open_x86(64)) {
        core16::Uc& uc = *uc_;
        std::set<std::uint64_t> own;   // (where the function judged starts, and the input's own bytes)
        for (std::uint64_t page = page_down(entry); page < entry + kJump; page += kPage) own.insert(page);
        map_image(uc, v.alone ? context.alone : context.running, own);
        if (rebuilt_) map_image(uc, context.rebuilt_calls ? *context.rebuilt_calls : *context.rebuilt, own);
        // (the function judged is itself: the images have a jump where it starts)
        const auto restore = [&](const Win64Lane::Image& from) {
            for (const Win64Lane::Image::Region& r : from.regions)
                if (entry >= r.va && entry < r.va + r.bytes.size())
                    uc.mem_write(entry, ByteView(r.bytes).subspan(static_cast<std::size_t>(entry - r.va), std::min<std::size_t>(kJump, r.bytes.size() - static_cast<std::size_t>(entry - r.va))));
        };
        if (rebuilt_ && entry >= context.rebuilt->base && entry < context.rebuilt->end) restore(*context.rebuilt);
        else restore(context.original);
        // every import slot lands on one answer of its own
        for (const auto& [slot, name] : context.original.slots) landed_.push_back(name);   // (lay_out put it there)
        const Bytes landing = landings(landed_.size());
        landing_size_ = landing.size();
        uc.mem_map(Win64Lane::kLandingBase, landing_size_);
        uc.mem_write(Win64Lane::kLandingBase, landing);
        uc.mem_map(Win64Lane::kReturnAddress, kPage);
        uc.mem_write(Win64Lane::kReturnAddress, landings(1));
        if (!context.callees.empty()) {
            const Bytes answers = landings(context.callees.size());
            callees_size_ = answers.size();
            uc.mem_map(context.callee_base, callees_size_);
            uc.mem_write(context.callee_base, answers);
        }
        uc.mem_map(Win64Lane::kScratchBase, Win64Lane::kScratchSize);
        uc.mem_write(Win64Lane::kScratchBase, scratch_bytes(v.fill));
        // the thread's and the process's environment blocks (GS's base) and the data the kernel shares
        uc.mem_map(Win64Lane::kTebBase, Win64Lane::kTebSize + Win64Lane::kPebSize);
        uc.mem_write(Win64Lane::kTebBase, teb_bytes());
        uc.mem_write(Win64Lane::kPebBase, peb_bytes(context.original.base));
        uc.mem_map(Win64Lane::kSharedUserData, Win64Lane::kSharedUserDataSize);
        uc.reg_write(reg("GS_BASE"), Win64Lane::kTebBase);
        Bytes thread(scratch_bytes(v.fill).begin(), scratch_bytes(v.fill).begin() + static_cast<std::ptrdiff_t>(kPage));
        for (int k = 0; k < 8; ++k) thread[static_cast<std::size_t>(k)] = static_cast<std::uint8_t>(Win64Lane::kThreadBase >> (8 * k));
        uc.mem_map(Win64Lane::kThreadBase, kPage);
        uc.mem_write(Win64Lane::kThreadBase, thread);
        uc.reg_write(reg("FS_BASE"), Win64Lane::kThreadBase);
        uc.mem_map(Win64Lane::kStackBase, Win64Lane::kStackSize);
        // the input's own bytes: over the scratch memory, the original's globals, or where nothing is
        for (const guided::MemInit& m : v.mem) {
            const std::uint64_t end = m.address + m.data.size();
            if (end <= m.address) continue;
            const bool scratch = m.address >= Win64Lane::kScratchBase && end <= Win64Lane::kScratchBase + Win64Lane::kScratchSize;
            // (only the writable sections: both sides read those at the original's addresses, but the rebuilt DLL keeps its own constants)
            const bool global = std::ranges::any_of(context.original.regions, [&](const Win64Lane::Image::Region& r) {
                return r.writable && m.address >= r.va && end <= r.va + r.bytes.size();
            });
            if (scratch || global) {
                uc.mem_write(m.address, m.data);
                continue;
            }
            bool made = true;
            for (std::uint64_t page = page_down(m.address); page < end && made; page += kPage) made = pages_.contains(page) || page_at(page);
            if (made) uc.mem_write(m.address, m.data);
        }
        uc.hook_add_mem_unmapped([this](core16::Uc&, std::uint64_t address, std::uint32_t) { return page_at(page_down(address)); });
        // the stack as a call leaves it: the return address, the 32 bytes kept for the register arguments, the rest above them
        rsp_ = Win64Lane::kStackBase + Win64Lane::kStackSize - 0x10000 - 8 - v.lower;
        const std::size_t n = std::min(std::max(v.args.size(), Win64Lane::kArguments), Win64Lane::kMostArguments);
        const std::span<const std::string_view> registers = called_.registers();
        Bytes frame(40 + 8 * (n - 4), 0);
        put_le64(frame, 0, Win64Lane::kReturnAddress);
        for (std::size_t a = registers.size(); a < v.args.size() && a < n; ++a)
            put_le64(frame, static_cast<std::size_t>(called_.args_at() + 8 * static_cast<std::int64_t>(a)), static_cast<std::uint64_t>(v.args[a]));
        uc.mem_write(rsp_, frame);
        uc.reg_write(reg("RSP"), rsp_);
        for (const Saved& s : kSaved) uc.reg_write(reg(s.name), s.sentinel ^ v.garbage);
        if (v.garbage != 0) {
            Bytes under(0x10000);
            for (std::size_t at = 0; at < under.size(); at += 8) put_le64(under, at, v.garbage + at);
            uc.mem_write(rsp_ - under.size(), under);
            for (const std::string_view r : {"R10", "R11"}) uc.reg_write(reg(r), v.garbage);
        }
        for (std::size_t a = 0; a < registers.size() && a < v.args.size(); ++a) uc.reg_write(reg(registers[a]), static_cast<std::uint64_t>(v.args[a]));
        // (and the registers its instructions never read an argument in)
        if (const auto known = context.arguments.find(entry); v.garbage != 0 && known != context.arguments.end())
            for (std::size_t a = 0; a < registers.size(); ++a)
                if (known->second.integer[a] == 0 && (known->second.maybe_integer >> a & 1) == 0) uc.reg_write(reg(registers[a]), v.garbage + 0x1010 * (a + 1));
        for (std::size_t a = 0; a < formats::pe_x64_arguments::floating_registers(called_.convention) && a < v.args.size(); ++a) {
            // (the same argument as a floating-point one: its number)
            const double as_double = static_cast<double>(v.args[a]);
            std::uint64_t bits = 0;
            std::memcpy(&bits, &as_double, sizeof bits);
            uc.reg_write(reg(kFloatRegisters[a]), bits);
        }
        uc.reg_write(reg("RAX"), 0);
    }

    core16::Uc& uc() { return *uc_; }
    std::uint64_t rsp() const { return rsp_; }

    // Garbage in the registers a call need not keep, after each call the code at `own` makes: what the function called happened to leave there is nothing it gave.
    // (Not in RAX and, in the System V convention, RDX: its result.)
    void spoil_after_calls(std::pair<std::uint64_t, std::uint64_t> own) {
        uc_->hook_add_code(
            [this](core16::Uc& m, std::uint64_t address, std::uint32_t size) {
                const std::uint64_t call = std::exchange(last_, address), after = std::exchange(next_, address + size);
                if (after != address || size == 0 || call == 0) return;
                const Bytes code = m.mem_read(call, static_cast<std::size_t>(after - call));
                const std::size_t op = !code.empty() && code[0] >= 0x40 && code[0] < 0x50 ? 1 : 0;   // (REX)
                const bool direct = op < code.size() && code[op] == 0xE8;
                if (!direct && !(op + 1 < code.size() && code[op] == 0xFF && (code[op + 1] >> 3 & 7) == 2)) return;
                Convention convention = called_.convention;
                if (direct && code.size() >= op + 5) {
                    std::int32_t away = 0;
                    std::memcpy(&away, code.data() + op + 1, 4);
                    if (const auto callee = context_.arguments.find(after + static_cast<std::uint64_t>(static_cast<std::int64_t>(away))); callee != context_.arguments.end()) {
                        if (callee->second.own_convention) return;
                        convention = callee->second.convention;
                    }
                }
                std::uint64_t n = 0;
                for (const std::string_view r : {"RCX", "R8", "R9", "R10", "R11"}) m.reg_write(reg(r), v_.garbage + 0x10100 * ++n);
                if (convention == Convention::SystemV)
                    for (const std::string_view r : {"RSI", "RDI"}) m.reg_write(reg(r), v_.garbage + 0x10100 * ++n);
                else m.reg_write(reg("RDX"), v_.garbage + 0x10100 * ++n);
            },
            own.first, own.second - 1);
    }
    const std::vector<std::pair<std::string, std::uint64_t>>& answered() const { return answered_; }
    // Memory at an address the next instruction reads, made now as it would be then.
    void make_ready(std::uint64_t address, unsigned size) {
        for (std::uint64_t page = page_down(address); page <= page_down(address + std::max(size, 1u) - 1); page += kPage) {
            try {
                (void)uc_->mem_read(page, 1);
            } catch (const emulate::unicorn_uc::UcFault&) {
                if (!page_at(page)) return;
            }
            if (page > ~std::uint64_t{0} - kPage) return;
        }
    }
    // The pages made, and what each was filled with.
    const std::set<std::uint64_t>& pages() const { return pages_; }
    ByteView filled(std::uint64_t page) const { return ByteView(scratch_bytes(v_.fill)).subspan(static_cast<std::size_t>(page % Win64Lane::kScratchSize), kPage); }

    // A value as both sides name it: the stack is laid out differently, and a rebuilt function stands for the original's.
    std::string argument(std::uint64_t value) const {
        if (value >= Win64Lane::kStackBase && value < Win64Lane::kStackBase + Win64Lane::kStackSize) return "stack";
        if (rebuilt_ && value >= context_.rebuilt->base && value < context_.rebuilt->end) {   // (a callback handed out)
            if (const auto o = context_.originals.find(value); o != context_.originals.end()) return std::format("{:x}", o->second);
        }   // (any other: as it is. The original has its own address there, and a number that only looks like one is the original's number too)
        return std::format("{:x}", value);
    }

    // Answer the calls that leave the code: imports, the other functions (Vector::alone) and system calls, each told to `record`.
    void listen(Record record) {
        record_ = std::move(record);
        uc_->hook_add_code(
            [this](core16::Uc& m, std::uint64_t address, std::uint32_t) {
                const std::uint64_t at = address - Win64Lane::kLandingBase;
                if (at % kLandingStep != 0 || at / kLandingStep >= landed_.size()) return;
                const std::string& name = landed_[static_cast<std::size_t>(at / kLandingStep)];
                tell([&] {
                    std::string call = name + "(";
                    if (const auto n = context_.argc.find(name); n != context_.argc.end()) {
                        for (int a = 0; a < std::min(n->second, 4); ++a) call += (a == 0 ? "" : ",") + argument(m.reg_read(reg(kArgRegisters[a])));
                    } else {
                        call += "?";
                    }
                    return call + ")";
                });
                m.reg_write(reg("RAX"), give(Win64Lane::answer(context_, name, v_)));
            },
            Win64Lane::kLandingBase, Win64Lane::kLandingBase + landing_size_ - 1);
        if (callees_size_ != 0)
            uc_->hook_add_code(
                [this](core16::Uc& m, std::uint64_t address, std::uint32_t) {
                    const std::uint64_t at = address - context_.callee_base;
                    if (at % kLandingStep != 0 || at / kLandingStep >= context_.callees.size()) return;
                    const Win64Lane::Callee& callee = context_.callees[static_cast<std::size_t>(at / kLandingStep)];
                    tell([&] { return std::format("{:x}({})", callee.va, arguments(m, callee.reads)); });
                    if (!callee.reads.returns) {
                        ended_ = true;
                        m.emu_stop();
                        return;
                    }
                    std::uint64_t given = give(static_cast<std::uint64_t>(v_.stub_ret.value_or(0)));
                    if (callee.reads.zero_above) given &= mask_of(4);   // (it gives back no more, and its callers count on that)
                    m.reg_write(reg("RAX"), given);
                    if (callee.reads.convention == Convention::SystemV) m.reg_write(reg("RDX"), given);   // (the second word of a result: the same on both sides)
                },
                context_.callee_base, context_.callee_base + callees_size_ - 1);
        // a system call: its number (EAX) and, where the stub's declaration says how many there are, its arguments as the kernel reads
        // them (R10 for RCX, then RDX, R8, R9, and the first two on the stack) -- else the number alone, compared as a call whose
        // arguments are not known; it gives back what the input says imports give
        uc_->hook_add_insn_syscall([this](core16::Uc& m) {
            tell([&] {
                const auto number = static_cast<std::uint32_t>(m.reg_read(reg("EAX")));
                // (the function judged is a stub itself: every argument it can pass on)
                const auto original = rebuilt_ ? context_.originals.find(entry_) : context_.originals.end();
                const bool own = context_.syscall_stubs.contains(original != context_.originals.end() ? original->second : entry_);
                const auto n = context_.syscall_argc.find(number);
                if (!own && n == context_.syscall_argc.end()) return std::format("syscall {:x}", number);
                const int count = own ? 6 : n->second;
                std::string call = std::format("syscall({:x}", number);
                static constexpr const char* kSyscallRegisters[] = {"R10", "RDX", "R8", "R9"};
                for (int a = 0; a < std::min(count, 4); ++a) call += "," + argument(m.reg_read(reg(kSyscallRegisters[a])));
                for (int slot = 0; slot < std::min(count - 4, 2); ++slot) {
                    const std::optional<std::uint64_t> word = read_stack(m, m.reg_read(reg("RSP")) + 0x28 + 8 * static_cast<std::uint64_t>(slot));
                    call += "," + (word ? argument(*word) : std::string("?"));
                }
                return call + ")";
            });
            m.reg_write(reg("RAX"), give(static_cast<std::uint64_t>(v_.stub_ret.value_or(0))));
        });
        // where no code is: everything between the images and the landings
        std::vector<std::pair<std::uint64_t, std::uint64_t>> code = {{context_.original.base, page_up(context_.original.end)},
                                                                     {Win64Lane::kLandingBase, Win64Lane::kLandingBase + landing_size_},
                                                                     {Win64Lane::kReturnAddress, Win64Lane::kReturnAddress + kPage}};
        if (rebuilt_) code.emplace_back(context_.rebuilt->base, page_up(context_.rebuilt->end));
        if (callees_size_ != 0) code.emplace_back(context_.callee_base, context_.callee_base + callees_size_);
        std::ranges::sort(code);
        std::uint64_t from = 0;
        code.emplace_back(~std::uint64_t{0}, ~std::uint64_t{0});
        for (const auto& [lo, hi] : code) {
            if (lo > from)
                uc_->hook_add_code(
                    [this](core16::Uc& m, std::uint64_t address, std::uint32_t) {
                        if (elsewhere_) return;
                        elsewhere_ = address;
                        m.emu_stop();
                    },
                    from, lo - 1);
            from = hi;
        }
    }

    // The run, and how it ended; `fault` is told of one (the emulator's words).
    std::string run(std::uint64_t most_steps, std::string* fault = nullptr) {
        std::uint64_t at = entry_;
        for (int calls = 0;; ++calls) {
            elsewhere_.reset();
            try {
                const auto began = std::chrono::steady_clock::now();
                uc_->emu_start(at, Win64Lane::kReturnAddress, static_cast<std::uint64_t>(context_.at_most.count()), most_steps);
                if (!ended_ && !elsewhere_ && uc_->reg_read(reg("RIP")) != Win64Lane::kReturnAddress && std::chrono::steady_clock::now() - began >= context_.at_most)
                    throw lane_common::OutOfTime(std::format("win64: the run from {:x} was stopped by the clock", entry_));
            } catch (const emulate::unicorn_uc::UcFault& e) {
                if (ended_) return std::string(compare::kExitNeverReturns);
                if (!elsewhere_ && e.code() == kFetchUnmapped) elsewhere_ = uc_->reg_read(reg("RIP"));
                if (!elsewhere_) {
                    if (fault != nullptr) *fault = e.what();
                    // (a fault is a fault: which access faults first -- a read, a write, a fetch -- is the emulated environment's, not the code's)
                    return std::string(kFault);
                }
            }
            if (ended_) return std::string(compare::kExitNeverReturns);
            if (!elsewhere_) return std::string(uc_->reg_read(reg("RIP")) == Win64Lane::kReturnAddress ? compare::kExitReturned : compare::kExitTruncated);
            if (calls == kMostElsewhere) return std::string(compare::kExitTruncated);
            // the call is answered, and the run goes on where it returns to
            const std::uint64_t sp = uc_->reg_read(reg("RSP"));
            const std::optional<std::uint64_t> back = read_stack(*uc_, sp);
            if (!back) return std::string(kFault);
            tell([&] { return "call " + argument(*elsewhere_); });
            const std::uint64_t given = give(static_cast<std::uint64_t>(v_.stub_ret.value_or(0)));
            uc_->reg_write(reg("RAX"), given);
            if (called_.convention == Convention::SystemV) uc_->reg_write(reg("RDX"), given);
            uc_->reg_write(reg("RSP"), sp + 8);
            at = *back;
            if (at == Win64Lane::kReturnAddress) {
                uc_->reg_write(reg("RIP"), at);
                return std::string(compare::kExitReturned);
            }
        }
    }

private:
    static constexpr int kFetchUnmapped = 8;      // UC_ERR_FETCH_UNMAPPED
    static constexpr std::size_t kJump = 14;      // the bytes of the jump put over a function's start, at most

    bool page_at(std::uint64_t page) {
        if (pages_.size() >= kMostPages || pages_.contains(page)) return false;
        try {
            uc_->mem_map(page, kPage);
            uc_->mem_write(page, filled(page));
        } catch (const emulate::unicorn_uc::UcFault&) {   // (no address the processor has)
            return false;
        }
        pages_.insert(page);
        return true;
    }

    void tell(const std::function<std::string()>& call) {
        if (record_) record_(call);
    }

    // What the next call answers: the input's own answer to it, else `usual`.
    std::uint64_t give(std::uint64_t usual) {
        const std::string turn = std::to_string(answered_.size());
        if (const auto own = v_.replies.find(turn); own != v_.replies.end()) usual = own->second;
        answered_.emplace_back(turn, usual);
        return usual;
    }

    // The arguments a function is known to read, each as wide as it reads it.
    std::string arguments(core16::Uc& m, const formats::pe_x64_arguments::Arguments& reads) const {
        std::string out;
        const auto add = [&](std::uint64_t value, unsigned bytes) { out += (out.empty() ? "" : ",") + argument(value & mask_of(bytes)); };
        const Called how{reads.convention};
        const std::span<const std::string_view> registers = how.registers();
        for (std::size_t k = 0; k < registers.size(); ++k)
            if (reads.integer[k] != 0) add(m.reg_read(reg(registers[k])), reads.integer[k]);
        for (std::size_t k = 0; k < reads.floating.size(); ++k)
            if (reads.floating[k] != 0) add(m.reg_read(reg(kFloatRegisters[k])), reads.floating[k]);
        const std::uint64_t sp = m.reg_read(reg("RSP"));
        for (const auto& [number, bytes] : reads.stack) {
            const std::optional<std::uint64_t> word = read_stack(m, sp + static_cast<std::uint64_t>(how.args_at() + 8 * static_cast<std::int64_t>(number)));
            if (word) add(*word, bytes);
            else out += ",?";
        }
        return out;
    }

    const Win64Lane::Context& context_;
    const Win64Lane::Vector& v_;
    std::uint64_t entry_ = 0;
    Called called_;
    bool rebuilt_ = false;
    std::unique_ptr<core16::Uc> uc_;
    std::vector<std::string> landed_;             // the import of each landing, in order
    std::uint64_t landing_size_ = 0, callees_size_ = 0, rsp_ = 0;
    std::set<std::uint64_t> pages_;
    std::vector<std::pair<std::string, std::uint64_t>> answered_;
    std::uint64_t last_ = 0, next_ = 0;           // (spoil_after_calls) the last instruction of its own it ran, and the one behind that
    bool ended_ = false;                          // it called a function that never returns
    std::optional<std::uint64_t> elsewhere_;      // where a call went that holds no code
    Record record_;
};

}  // namespace

void Win64Lane::finish(Context& context, std::span<const std::uint64_t> starts) {
    context.syscall_stubs.clear();
    context.callees.clear();
    context.alone = context.original;
    context.running = context.original;
    std::set<std::uint64_t> all(starts.begin(), starts.end());
    for (const auto& [rebuilt, original] : context.originals) all.insert(original);
    const auto jump = [](Image& image, std::uint64_t at, ByteView code) {
        for (Image::Region& r : image.regions)
            if (at >= r.va && at + code.size() <= r.va + r.bytes.size()) std::ranges::copy(code, r.bytes.begin() + static_cast<std::ptrdiff_t>(at - r.va));
    };
    if (context.rebuilt) {
        context.rebuilt_calls = context.rebuilt;
        // jmp rel32, or from further away jmp qword ptr [rip+0] ; <the original's address>   -- 14 bytes: Visual C++ starts every x64 function 16 bytes from
        // the last (clang puts a function's own constants right behind the one before)
        for (const auto& [at, original] : context.originals) {
            if (const std::int64_t away = static_cast<std::int64_t>(original - (at + 5)); away >= -0x80000000LL && away <= 0x7FFFFFFF) {
                Bytes near_jump = {0xE9};
                for (int k = 0; k < 4; ++k) near_jump.push_back(static_cast<std::uint8_t>(static_cast<std::uint64_t>(away) >> (8 * k)));
                jump(*context.rebuilt_calls, at, near_jump);
                continue;
            }
            Bytes code = {0xFF, 0x25, 0, 0, 0, 0};
            const Bytes to = le64(original);
            code.insert(code.end(), to.begin(), to.end());
            jump(*context.rebuilt_calls, at, code);
        }
    }
    context.callee_base = page_up(std::max(context.original.end, context.rebuilt ? context.rebuilt->end : 0)) + 0x10000;
    for (auto at = all.begin(); at != all.end(); ++at) {
        const std::uint64_t va = *at;
        const Image::Region* region = nullptr;
        for (const Image::Region& r : context.original.regions)
            if (va >= r.va && va < r.va + r.bytes.size()) region = &r;
        if (region == nullptr) continue;
        const auto next = std::next(at);
        ByteView code = ByteView(region->bytes).subspan(static_cast<std::size_t>(va - region->va));
        if (const auto number = decompile::c_text::system_call_number(code.first(std::min<std::size_t>({code.size(), 64, next != all.end() ? static_cast<std::size_t>(*next - va) : 64})))) {
            // (recorded as the system call it is, with what its calls give it where no declaration says)
            context.syscall_stubs.insert(va);
            if (const auto given = context.arguments.find(va); given != context.arguments.end() && given->second.handed && !context.declared_syscalls.contains(*number)) {
                const int count = static_cast<int>(std::ranges::count_if(given->second.integer, [](std::uint8_t n) { return n != 0; }) + static_cast<std::ptrdiff_t>(given->second.stack.size()));
                const auto [known, fresh] = context.syscall_argc.try_emplace(*number, std::min(count, 6));
                if (!fresh) known->second = std::min(known->second, count);
            }
            continue;
        }
        const auto reads = context.arguments.find(va);
        // One that calls nothing (strlen, memset) runs: what it does to the memory it is given is the caller's business. So does one C does not call
        // the usual way (__chkstk), and the check of the stack's cookie (`cmp rcx, [cookie]`), whose argument is the frame's own.
        constexpr std::size_t kNear = 5;
        if (reads == context.arguments.end() || (!reads->second.calls && reads->second.returns) || reads->second.own_convention || code.size() < kNear) continue;
        if (next != all.end() && *next < va + kNear) continue;
        if (code[0] == 0x48 && code[1] == 0x3B && code[2] == 0x0D) continue;
        const std::int64_t away = static_cast<std::int64_t>(context.callee_base + kLandingStep * context.callees.size() - (va + kNear));
        if (away > 0x7FFFFFFF) break;
        Bytes near_jump = {0xE9};
        for (int k = 0; k < 4; ++k) near_jump.push_back(static_cast<std::uint8_t>(static_cast<std::uint64_t>(away) >> (8 * k)));
        jump(context.alone, va, near_jump);
        if (!reads->second.returns) jump(context.running, va, near_jump);
        context.callees.push_back({va, reads->second});
    }
    std::string facts;
    for (const auto& [name, count] : context.argc) facts += std::format("{}:{};", name, count);
    for (const auto& [number, count] : context.syscall_argc) facts += std::format("{:x}:{};", number, count);
    for (const std::uint64_t stub : context.syscall_stubs) facts += std::format("{:x};", stub);
    for (const auto& [va, a] : context.arguments) {
        facts += std::format("{:x}:{}{}{}{}", va, a.calls, a.own_convention, a.result, a.zero_above ? "z" : "");
        if (a.convention == Convention::SystemV) facts += a.pair ? "vv" : "v";
        for (const std::uint8_t n : a.integer) facts += std::format(",{}", n);
        for (const std::uint8_t n : a.floating) facts += std::format(",{}", n);
        for (const auto& [number, bytes] : a.stack) facts += std::format(",{}:{}", number, bytes);
    }
    lay_out(context.original, context.original.slots);
    lay_out(context.alone, context.original.slots);
    lay_out(context.running, context.original.slots);
    if (context.rebuilt) lay_out(*context.rebuilt, {});
    if (context.rebuilt_calls) lay_out(*context.rebuilt_calls, {});
    context.facts = crypto::to_hex(crypto::sha1(Bytes(facts.begin(), facts.end())));
}

compare::Fingerprint Win64Lane::fingerprint(const Context& context, std::uint64_t entry, const Vector& v, bool rebuilt, int result_kind,
                                            std::optional<std::pair<std::uint64_t, std::uint64_t>> own, Traced* traced, std::uint64_t most_steps) {
    compare::Fingerprint fp;
    try {
        const Called how = called(context, entry);
        Machine machine(context, entry, v, rebuilt);
        core16::Uc* uc = &machine.uc();
        // (the first calls as they are; of all after them, how many they were and a sum of them: every call is compared, and only the first are told apart)
        constexpr std::size_t kCallsKept = 64;
        std::uint64_t more_calls = 0, sum = 0xCBF29CE484222325;
        machine.listen([&](const std::function<std::string()>& call) {
            if (fp.deps.size() < kCallsKept) {
                fp.deps.push_back(call());
                return;
            }
            ++more_calls;
            for (const char c : call() + "\n") sum = (sum ^ static_cast<std::uint8_t>(c)) * 0x100000001B3;
        });
        std::vector<bool> covered(own ? static_cast<std::size_t>(own->second - own->first) : 0);
        const std::set<std::uint64_t>* from_table = nullptr;   // the places the switch whose jump was run last has
        bool past_table = false;
        if (own)
            uc->hook_add_code(
                [&](core16::Uc&, std::uint64_t address, std::uint32_t) {
                    covered[static_cast<std::size_t>(address - own->first)] = true;
                    if (from_table != nullptr && !std::exchange(from_table, nullptr)->contains(address)) past_table = true;
                    if (const auto table = context.tables.find(address); table != context.tables.end()) from_table = &table->second;
                },
                own->first, own->second - 1);
        if (own && v.garbage != 0) machine.spoil_after_calls(*own);
        std::string fault;
        const std::string exit = machine.run(most_steps, &fault);
        if (traced != nullptr && !fault.empty())
            traced->fault = std::format("{} at rip {:x} (rax {:x} rcx {:x} rdx {:x} rsp {:x})", fault, uc->reg_read(reg("RIP")), uc->reg_read(reg("RAX")),
                                        uc->reg_read(reg("RCX")), uc->reg_read(reg("RDX")), uc->reg_read(reg("RSP")));
        if (more_calls != 0) {
            // (a run cut off is so after as many calls as its compiler's instructions let it make)
            if (exit == compare::kExitTruncated) fp.deps.emplace_back("...");
            else fp.deps.push_back(std::format("{} calls more, {:x}", more_calls, sum));
        }
        fp.exit = exit;
        fp.truncated = exit == compare::kExitTruncated;
        // (a compiler leaves a switch's test out where the value has no other: what the original does with one is no behaviour of the program's)
        if (past_table || from_table != nullptr) fp.err = "a switch was given a value its table has nothing for";
        for (std::size_t k = 0; k < covered.size(); ++k)
            if (covered[k]) fp.cov.push_back(static_cast<std::int64_t>(own->first + k));
        if (exit == compare::kExitReturned) {
            const bool floating = result_kind == kFloatFour || result_kind == kFloatEight;   // (in XMM0)
            std::uint64_t result = uc->reg_read(reg(floating ? "XMM0" : "RAX"));
            if (rebuilt)
                if (const auto o = context.originals.find(result); o != context.originals.end()) result = o->second;   // (a function given back)
            if (result >= kStackBase && result < kStackBase + kStackSize) result = kStackBase;   // (a place in the frame: laid out differently)
            // (what it leaves above the part of RAX it sets is no result)
            const auto original = rebuilt ? context.originals.find(entry) : context.originals.end();
            if (const auto known = context.arguments.find(original != context.originals.end() ? original->second : entry); known != context.arguments.end() && !floating)
                result &= mask_of(known->second.result);
            if (how.pair && result_kind == 0) {   // (both words of it, as one number)
                if (traced != nullptr) traced->low = result;
                std::uint64_t high = uc->reg_read(reg("RDX"));
                if (rebuilt)
                    if (const auto o = context.originals.find(high); o != context.originals.end()) high = o->second;
                if (high >= kStackBase && high < kStackBase + kStackSize) high = kStackBase;
                if (traced != nullptr) traced->high = high;
                result ^= (high + 0x9E3779B97F4A7C15) * 0xBF58476D1CE4E5B9;
            }
            if (result_kind == kLowFourBytes || result_kind == kFloatFour) result &= mask_of(4);   // (a 32-bit result: what is above it nobody may read)
            fp.ret = result_kind == kNoResult ? 0 : static_cast<std::int64_t>(result);
            fp.ret_width = 64;   // (RAX whole: the high half of a pointer or a 64-bit integer is a result)
            fp.pop = static_cast<std::int64_t>(uc->reg_read(reg("RSP")) - machine.rsp());
            bool saved = true;
            for (const Saved& s : kSaved) saved = saved && (!how.saves(s.name) || uc->reg_read(reg(s.name)) == (s.sentinel ^ v.garbage));
            fp.saved = saved;
        }
        // what it left: the memory behind the pointer arguments, the environment blocks, the module's writable data
        Bytes left = uc->mem_read(kScratchBase, kScratchSize);
        const Bytes blocks = uc->mem_read(kTebBase, kTebSize + kPebSize);
        left.insert(left.end(), blocks.begin(), blocks.end());
        for (std::size_t n = 0; n < context.original.regions.size(); ++n) {
            const Image::Region& r = context.original.regions[n];
            if (!r.writable) continue;
            Bytes now = uc->mem_read(r.va, r.bytes.size());
            // (code in memory that can be written: where the function judged starts, the original's run has its own bytes, the rebuilt one's the jump of
            // every other function)
            constexpr std::size_t kNear = 5;
            if (const std::uint64_t at = entry - r.va; !rebuilt && entry >= r.va && at + kNear <= now.size() && std::equal(now.begin() + static_cast<std::ptrdiff_t>(at), now.begin() + static_cast<std::ptrdiff_t>(at + kNear), r.bytes.begin() + static_cast<std::ptrdiff_t>(at))) {
                const Image& ran = v.alone ? context.alone : context.running;
                if (n < ran.regions.size()) std::copy_n(ran.regions[n].bytes.begin() + static_cast<std::ptrdiff_t>(at), kNear, now.begin() + static_cast<std::ptrdiff_t>(at));
            }
            left.insert(left.end(), now.begin(), now.end());
        }
        // ... an address in its own frame, or of a rebuilt function, stored there being the same on both sides
        const auto same = [&](std::uint64_t value) {
            if (value >= kStackBase && value < kStackBase + kStackSize) return kStackBase;
            if (rebuilt)
                if (const auto o = context.originals.find(value); o != context.originals.end()) return o->second;
            return value;
        };
        for (std::size_t at = 0; at + 8 <= left.size(); at += 8) {
            std::uint64_t value = 0;
            std::memcpy(&value, left.data() + at, 8);
            if (const std::uint64_t as = same(value); as != value) std::memcpy(left.data() + at, &as, 8);
        }
        // ... and what it changed of the pages it was given on the way (but for the stack's own)
        std::string more;
        for (const std::uint64_t page : machine.pages()) {
            if (page < kStackBase && page + 0x1000000 >= kStackBase) continue;
            Bytes now = uc->mem_read(page, kPage);
            const ByteView was = machine.filled(page);
            if (std::ranges::equal(now, was)) continue;
            // (what it stored behind a pointer that is a small number, as an allocator answers in some runs, is not at multiples of 8: such an address there)
            for (std::size_t at = 1; at + 8 <= kPage; ++at) {
                if (at % 8 == 0) continue;
                std::uint64_t value = 0;
                std::memcpy(&value, now.data() + at, 8);
                if (value < kStackBase || value >= 0x100000000) continue;
                if (const std::uint64_t as = same(value); as != value && std::memcmp(now.data() + at, was.data() + at, 8) != 0) std::memcpy(now.data() + at, &as, 8), at += 7;
            }
            for (std::size_t at = 0; at < kPage; at += 8) {
                std::uint64_t value = 0, before = 0;
                std::memcpy(&value, now.data() + at, 8);
                std::memcpy(&before, was.data() + at, 8);
                if (value == before) continue;
                more += std::format("{:x}={:x};", page + at, same(value));
                if (traced != nullptr) traced->elsewhere[page + at] = same(value);
            }
        }
        Bytes all = left;
        all.insert(all.end(), more.begin(), more.end());
        fp.writes = crypto::to_hex(crypto::sha1(all));
        if (traced != nullptr) {
            traced->left = std::move(left);
            for (const Saved& s : kSaved) traced->saved += !how.saves(s.name) || uc->reg_read(reg(s.name)) == s.sentinel ? "" : std::format(" {}={:x}", s.name, uc->reg_read(reg(s.name)));
        }
    } catch (const emulate::unicorn_uc::UcFault& e) {   // (the machine could not be set up: no observation)
        fp.err = std::string("emulator: ") + e.what();
    }
    return fp;
}

// ---- guided inputs -------------------------------------------------------------------------------------------------------------

namespace {

constexpr int kSwitchRuns = 40;                   // runs spent on the cases of switches
constexpr std::uint64_t kMostCases = 64;          // a bound above this is not taken for a switch's
constexpr std::size_t kMostBranches = 1024;       // decisions a trace keeps (a loop makes one each time round)
constexpr int kGuidedRuns = 384;                  // runs of the original spent turning comparisons
constexpr int kGuidedKept = 64;                   // inputs of those kept
constexpr std::uint64_t kTraceIdle = 6000;        // ... that goes round in a loop: it is left after so many
constexpr std::uint64_t kTraceSteps = 40000;      // instructions of a run that is only looked at

// One instruction of the original as the trace reads it.
struct Decoded {
    enum class What : std::uint8_t { Other, Compare, Decision, Load, Call, Neutral };
    // What it does to where values came from.
    enum class Moves : std::uint8_t { Nothing, Writes, Copy, Load, Store, Lea, Push, Pop, Arithmetic, Choose, SignExtendRax, Wide, VectorLoad, VectorStore };
    What what = What::Other;
    guided::CompareOp op = guided::CompareOp::Other;
    std::string cc;                                     // Decision: the condition
    bool jump = false;                                  // Decision: a conditional jump (not setcc/cmovcc)
    bool writes = false;                                // Compare: it writes its first operand (all but cmp and test)
    std::uint32_t size = 0;
    std::vector<std::optional<Win64Lane::Operand>> ops;
    bool indirect = false;                              // an indirect jmp
    Moves moves = Moves::Nothing;
    bool is_signed = false;                             // Copy, Load: the value is sign-extended
    guided::Origin::Op does = guided::Origin::Op::Add;  // Arithmetic (`sub`: Add, `less` set)
    bool less = false;
    std::string vector;                                 // VectorLoad, VectorStore: the register ("XMM3")
    unsigned vector_size = 16;
};

// How many of a function's instructions its start leads to, padding left out: what stands behind them belongs to nothing that calls it. All of them where a jump
// goes through a register or a table: where it leads is not to be seen.
std::int64_t reached_from_start(const std::vector<platforms::Insn>& all, std::uint64_t start) {
    std::map<std::uint64_t, const platforms::Insn*> at;
    for (const platforms::Insn& insn : all) at.emplace(static_cast<std::uint64_t>(insn.address), &insn);
    const auto is_padding = [](const platforms::Insn& insn) { return insn.mnemonic == "nop" || insn.mnemonic == "int3"; };
    std::set<std::uint64_t> seen;
    std::vector<std::uint64_t> todo{start};
    std::int64_t count = 0;
    while (!todo.empty()) {
        std::uint64_t address = todo.back();
        todo.pop_back();
        for (auto i = at.find(address); i != at.end() && seen.insert(address).second; i = at.find(address)) {
            const platforms::Insn& insn = *i->second;
            count += is_padding(insn) ? 0 : 1;
            address += insn.size;
            if (insn.mnemonic.find("ret") != std::string::npos || insn.mnemonic == "int3" || insn.mnemonic == "ud2" || insn.mnemonic == "hlt") break;
            if (!insn.mnemonic.starts_with("j") && !insn.mnemonic.starts_with("loop")) continue;
            const std::optional<std::uint64_t> to = insn.op_str.starts_with("0x") ? text::parse_int<std::uint64_t>(std::string_view(insn.op_str).substr(2), 16) : std::nullopt;
            if (!to) return std::ranges::count_if(all, [&](const platforms::Insn& one) { return !is_padding(one); });
            todo.push_back(*to);
            if (insn.mnemonic == "jmp") break;
        }
    }
    return count;
}

Decoded decode(const platforms::Insn& insn) {
    Decoded d;
    d.size = insn.size;
    const std::string_view m = insn.mnemonic;
    d.ops = Win64Lane::operands(insn.op_str);
    const auto kind_is = [&](std::size_t k, Win64Lane::Operand::Kind kind) { return d.ops.size() > k && d.ops[k] && d.ops[k]->kind == kind; };
    using Kind = Win64Lane::Operand::Kind;
    const auto first_is = [&](std::string_view full) {
        if (!kind_is(0, Kind::Reg)) return false;
        const std::optional<Gpr> g = gpr(d.ops[0]->reg);
        return g && g->full == full;
    };
    const bool to_register = kind_is(0, Kind::Reg);
    if (m == "jmp") {
        d.indirect = !d.ops.empty() && d.ops[0] && d.ops[0]->kind != Kind::Imm;
    } else if (m.starts_with("j") || m.starts_with("set") || m.starts_with("cmov")) {
        const std::string_view cc = m.substr(m.starts_with("j") ? 1 : m.starts_with("set") ? 3 : 4);
        if (Win64Lane::condition(cc, 0, 0)) {
            d.what = Decoded::What::Decision;
            d.cc = std::string(cc);
            d.jump = m.starts_with("j");
            d.moves = d.jump ? Decoded::Moves::Nothing : m.starts_with("cmov") ? Decoded::Moves::Choose : Decoded::Moves::Writes;
        }
    } else if (m == "cmp" || m == "test" || m == "sub" || m == "and" || m == "or" || m == "xor" || m == "add" || m == "dec" || m == "inc") {
        const bool zeroing = m == "xor" && kind_is(0, Kind::Reg) && kind_is(1, Kind::Reg) && d.ops[0]->reg == d.ops[1]->reg;
        d.writes = m != "cmp" && m != "test";
        if (!first_is("RSP") && !first_is("RBP") && !zeroing) {
            d.what = Decoded::What::Compare;
            d.op = m == "cmp" || m == "sub" ? guided::CompareOp::Other : guided::parse_compare_op(m);
        }
        if (d.writes) {
            d.moves = zeroing ? Decoded::Moves::Writes : Decoded::Moves::Arithmetic;
            d.less = m == "sub" || m == "dec";
            d.does = m == "and" ? guided::Origin::Op::And : m == "or" ? guided::Origin::Op::Or : m == "xor" ? guided::Origin::Op::Xor : guided::Origin::Op::Add;
        }
    } else if ((m == "mov" || m == "movabs" || m == "movzx" || m == "movsx" || m == "movsxd") && d.ops.size() == 2 && d.ops[0] && d.ops[1]) {
        d.what = to_register && kind_is(1, Kind::Mem) ? Decoded::What::Load : Decoded::What::Neutral;
        d.is_signed = m == "movsx" || m == "movsxd";
        d.moves = !to_register ? Decoded::Moves::Store : kind_is(1, Kind::Mem) ? Decoded::Moves::Load : kind_is(1, Kind::Reg) ? Decoded::Moves::Copy : Decoded::Moves::Writes;
    } else if (m == "call") {
        d.what = Decoded::What::Call;
    } else if (m == "lea" || m == "push" || m == "pop") {
        d.what = Decoded::What::Neutral;   // (leaves the flags as they were)
        d.moves = m == "lea" ? Decoded::Moves::Lea : m == "push" ? Decoded::Moves::Push : Decoded::Moves::Pop;
    } else if (m == "nop") {
        d.what = Decoded::What::Neutral;
    } else if (m == "shl" || m == "shr" || m == "imul" || m == "neg" || m == "not") {
        d.moves = m == "imul" && d.ops.size() == 1 ? Decoded::Moves::Wide : Decoded::Moves::Arithmetic;
        d.does = m == "shl" ? guided::Origin::Op::ShiftLeft : m == "shr" ? guided::Origin::Op::ShiftRight : m == "imul" ? guided::Origin::Op::Multiply
                 : m == "neg" ? guided::Origin::Op::Negate : guided::Origin::Op::Not;
    } else if (m == "cdqe") {
        d.what = Decoded::What::Neutral;
        d.moves = Decoded::Moves::SignExtendRax;
    } else if (m == "mul" || m == "div" || m == "idiv" || m == "cdq" || m == "cqo" || m == "cwde" || m == "cpuid" || m == "rdtsc") {
        d.moves = Decoded::Moves::Wide;
    } else {
        if (m.starts_with("mov")) d.what = Decoded::What::Neutral;
        d.moves = Decoded::Moves::Writes;
        if (m == "movups" || m == "movaps" || m == "movdqu" || m == "movdqa" || m == "movupd" || m == "movapd" || m == "movq" || m == "movd" || m == "movsd" || m == "movss") {
            d.vector_size = m == "movq" || m == "movsd" ? 8 : m == "movd" || m == "movss" ? 4 : 16;
            const auto parts = text::split(insn.op_str, ',');
            for (std::size_t k = 0; k < 2 && parts.size() == 2; ++k)
                if (const std::string_view name = text::trim(parts[k], " "); name.starts_with("xmm") && kind_is(1 - k, Kind::Mem)) {
                    d.vector = text::upper(name);
                    d.moves = k == 0 ? Decoded::Moves::VectorLoad : Decoded::Moves::VectorStore;
                }
        }
        if (d.moves == Decoded::Moves::Writes && d.vector.empty())
            if (const std::string_view name = text::trim(std::string_view(insn.op_str).substr(0, std::string_view(insn.op_str).find(',')), " "); name.starts_with("xmm")) d.vector = text::upper(name);
    }
    return d;
}

// Where the values in the registers and in the memory the function wrote came from, kept as it runs.
class Followed {
public:
    using Origin = guided::Origin;
    // `args_at`: where the first argument's home is; the others follow, eight bytes apart.
    Followed(std::uint64_t args_at, const std::vector<std::int64_t>& args, const Called& how) : args_at_(args_at), how_(how) {
        const std::span<const std::string_view> in = how.registers();
        for (std::size_t k = 0; k < in.size() && k < args.size(); ++k) registers_[std::string(in[k])] = {Origin::Kind::Arg, k, {}, 8, {}, static_cast<std::uint64_t>(args[k])};
    }

    std::optional<Origin> of_register(std::string_view name) const {
        const std::optional<Gpr> g = gpr(name);
        if (!g || g->high) return std::nullopt;
        const auto it = registers_.find(g->full);
        return it == registers_.end() ? std::nullopt : std::optional(it->second);
    }

    // What `size` bytes at `address` hold, now `value`.
    std::optional<Origin> of_memory(std::uint64_t address, unsigned size, std::uint64_t value) const {
        if (auto it = written_.upper_bound(address); it != written_.begin()) {
            --it;
            const auto& [from, held] = *it;
            if (address + size <= from + held.size) {
                if (!held.origin) return std::nullopt;
                if (held.block) return of_memory_itself(held.origin->index + (address - from), size, value);
                Origin o = *held.origin;
                if (address != from) o.done(Origin::Op::ShiftRight, 8 * (address - from), 8);
                if (size < 8) o.done(Origin::Op::ZeroExtend, size, 8);
                return o;
            }
            if (address < from + held.size) return std::nullopt;   // (partly)
        }
        if (const auto next = written_.lower_bound(address); next != written_.end() && next->first < address + size) return std::nullopt;
        return of_memory_itself(address, size, value);
    }

    void set(std::string_view name, std::optional<Origin> origin) {
        const std::optional<Gpr> g = gpr(name);
        if (!g) return;
        if (!origin || g->high || g->size < 4 || origin->steps.size() > kMostSteps) registers_.erase(std::string(g->full));
        else registers_.insert_or_assign(std::string(g->full), std::move(*origin));
    }
    void set_vector(const std::string& name, std::optional<std::uint64_t> address) {
        if (address) vectors_[name] = *address;
        else vectors_.erase(name);
    }
    void write(std::uint64_t address, unsigned size, std::optional<Origin> origin) { put(address, {size, std::move(origin), false}); }
    void write_vector(std::uint64_t address, unsigned size, const std::string& name) {
        const auto from = vectors_.find(name);
        put(address, from == vectors_.end() ? Held{size, std::nullopt, true} : Held{size, Origin{Origin::Kind::Memory, from->second, {}, size, {}, 0}, true});
    }
    void call() {
        for (const std::string_view r : {"RAX", "RCX", "RDX", "R8", "R9", "R10", "R11"}) registers_.erase(std::string(r));
        if (how_.convention == Convention::SystemV)
            for (const std::string_view r : {"RSI", "RDI"}) registers_.erase(std::string(r));
        for (const std::string_view r : {"XMM0", "XMM1", "XMM2", "XMM3", "XMM4", "XMM5"}) vectors_.erase(std::string(r));
    }

private:
    static constexpr std::size_t kMostSteps = 12;
    struct Held {
        unsigned size = 8;
        std::optional<Origin> origin;   // nullopt: a value nothing is known of
        bool block = false;             // a copy of memory, byte for byte: `origin` is its first byte
    };

    std::optional<Origin> of_memory_itself(std::uint64_t address, unsigned size, std::uint64_t value) const {
        if (address >= Win64Lane::kStackBase && address < Win64Lane::kStackBase + Win64Lane::kStackSize) {
            if (address < args_at_ + 8 * how_.registers().size() || (address - args_at_) % 8 + size > 8) return std::nullopt;
            const std::uint64_t number = (address - args_at_) / 8;
            if (number >= Win64Lane::kMostArguments || (address - args_at_) % 8 != 0) return std::nullopt;
            return Origin{Origin::Kind::Arg, number, {}, size, {}, value};
        }
        return Origin{Origin::Kind::Memory, address, {}, size, {}, value};
    }

    void put(std::uint64_t address, Held held) {
        if (written_.size() > 4096) written_.clear();   // (a long loop over memory: what it writes is not looked back at)
        auto it = written_.lower_bound(address);
        if (it != written_.begin())
            if (const auto before = std::prev(it); before->first + before->second.size > address) it = before;
        while (it != written_.end() && it->first < address + held.size) it = written_.erase(it);
        written_.emplace(address, std::move(held));
    }

    std::uint64_t args_at_ = 0;
    Called how_;
    std::map<std::string, Origin, std::less<>> registers_;
    std::map<std::string, std::uint64_t> vectors_;   // a vector register holding a copy of memory: from where
    std::map<std::uint64_t, Held> written_;
};

// The register's value as wide as it is (AH: bits 8-15).
std::uint64_t register_value(core16::Uc& uc, std::string_view name) {
    const std::optional<Gpr> g = gpr(name);
    if (!g) return 0;
    std::uint64_t v = uc.reg_read(reg(g->full));
    if (g->high) v >>= 8;
    return v & mask_of(g->size);
}

std::uint64_t address_of(core16::Uc& uc, const Win64Lane::Operand& o, std::uint64_t next) {
    std::uint64_t a = o.imm;
    if (o.base == "RIP") a += next;
    else if (!o.base.empty()) a += register_value(uc, o.base);
    if (!o.index.empty()) a += register_value(uc, o.index) * o.scale;
    return a;
}

std::optional<std::uint64_t> read_le(core16::Uc& uc, std::uint64_t at, unsigned size) {
    try {
        const Bytes b = uc.mem_read(at, size);
        std::uint64_t v = 0;
        for (unsigned k = 0; k < size; ++k) v |= static_cast<std::uint64_t>(b[k]) << (8 * k);
        return v;
    } catch (const emulate::unicorn_uc::UcFault&) {
        return std::nullopt;
    }
}

}  // namespace

std::optional<Win64Lane::Trace> Win64Lane::trace(const Context& context, std::uint64_t entry, std::pair<std::uint64_t, std::uint64_t> span, const Vector& v) {
    thread_local platforms::DecoderSet decoders;
    const platforms::Decoder& decoder = decoders.get(platforms::Arch::X86, 64);
    Trace t;
    try {
        Machine made(context, entry, v, false);
        core16::Uc& uc = made.uc();
        made.listen(nullptr);

        std::unordered_map<std::uint64_t, Decoded> code;   // the instructions met, by address
        const auto decoded = [&](std::uint64_t address) -> const Decoded* {
            if (const auto it = code.find(address); it != code.end()) return &it->second;
            const std::optional<Bytes> bytes = [&]() -> std::optional<Bytes> {
                try {
                    return uc.mem_read(address, 16);
                } catch (const emulate::unicorn_uc::UcFault&) {
                    return std::nullopt;
                }
            }();
            if (!bytes) return nullptr;
            const std::vector<platforms::Insn> one = decoder.disasm(*bytes, address, 1);
            if (one.empty()) return nullptr;
            return &code.emplace(address, decode(one[0])).first->second;
        };
        std::optional<guided::Compare> pending;                   // the comparison the next decision reads
        guided::Observation& o = t.observation;
        const Called how = called(context, entry);
        o.args_at = made.rsp() + static_cast<std::uint64_t>(how.args_at());   // the home of argument 0; the others follow, eight bytes apart
        o.stack_low = kStackBase;
        o.stack_high = made.rsp() + 8;
        if (how.convention == Convention::SystemV) o.stack_args_at = made.rsp() + static_cast<std::uint64_t>(how.on_stack());
        Followed followed(*o.args_at, v.args, how);
        std::optional<std::size_t> asked;                         // a call was made when so many had been answered
        std::uint64_t since_new = 0;                              // instructions of its own since the last that had not run before
        const Decoded* last = nullptr;                            // the last instruction of its own that began


        struct Value {
            std::optional<std::uint64_t> value, at;
            std::optional<guided::Origin> from;
        };
        const auto value_of = [&](const Operand& op, unsigned size, std::uint64_t next) -> Value {
            switch (op.kind) {
            case Operand::Kind::Imm: return {op.imm & mask_of(size), std::nullopt, std::nullopt};
            case Operand::Kind::Reg: {
                Value v{register_value(uc, op.reg) & mask_of(size), std::nullopt, followed.of_register(op.reg)};
                if (v.from && v.from->steps.empty() && v.from->kind == guided::Origin::Kind::Memory && v.from->size >= size) v.at = v.from->index;
                return v;
            }
            case Operand::Kind::Mem: {
                Value v;
                v.at = address_of(uc, op, next);
                made.make_ready(*v.at, size);
                v.value = read_le(uc, *v.at, size);
                if (v.value) v.from = followed.of_memory(*v.at, size, *v.value);
                return v;
            }
            }
            return {};
        };
        // What the instruction does to where values came from (before it runs; `taken`: a cmov that moves).
        const auto move = [&](const Decoded& d, std::uint64_t next, bool taken) {
            using Moves = Decoded::Moves;
            using Op = guided::Origin::Op;
            const Operand* const to = !d.ops.empty() && d.ops[0] ? &*d.ops[0] : nullptr;
            const Operand* const from = d.ops.size() > 1 && d.ops[1] ? &*d.ops[1] : nullptr;
            const auto writes = [&](std::optional<guided::Origin> origin) {   // the first operand
                if (to == nullptr) return;
                if (to->kind == Operand::Kind::Reg) followed.set(to->reg, std::move(origin));
                else if (to->kind == Operand::Kind::Mem) followed.write(address_of(uc, *to, next), to->size != 0 ? to->size : 8, std::move(origin));
            };
            switch (d.moves) {
            case Moves::Nothing: break;
            case Moves::Writes:
                if (!d.vector.empty()) followed.set_vector(d.vector, std::nullopt);
                else writes(std::nullopt);
                break;
            case Moves::Choose:
                if (!taken) break;
                [[fallthrough]];
            case Moves::Copy:
            case Moves::Load: {
                const unsigned size = from == nullptr ? 0 : from->size != 0 ? from->size : to->size;
                Value v = from == nullptr ? Value{} : value_of(*from, size, next);
                if (v.from && size < 8) v.from->done(d.is_signed ? Op::SignExtend : Op::ZeroExtend, size, d.is_signed ? to->size : 8);
                writes(std::move(v.from));
                break;
            }
            case Moves::Store: {
                const unsigned size = to == nullptr ? 8 : to->size != 0 ? to->size : from != nullptr && from->size != 0 ? from->size : 8;
                std::optional<guided::Origin> origin = from != nullptr && from->kind == Operand::Kind::Reg ? followed.of_register(from->reg) : std::nullopt;
                if (to != nullptr) followed.write(address_of(uc, *to, next), size, std::move(origin));
                break;
            }
            case Moves::Lea: {
                std::optional<guided::Origin> origin;
                if (from != nullptr && from->kind == Operand::Kind::Mem) {
                    const std::uint64_t whole = address_of(uc, *from, next);
                    if (!from->base.empty() && from->base != "RIP") origin = followed.of_register(from->base);
                    if (!origin && !from->index.empty()) {
                        origin = followed.of_register(from->index);
                        if (origin && from->scale != 1) origin->done(Op::Multiply, from->scale, 8);
                    }
                    if (origin) origin->done(Op::Add, whole - origin->value, 8);
                    if (origin && to->size == 4) origin->done(Op::ZeroExtend, 4, 8);
                }
                writes(std::move(origin));
                break;
            }
            case Moves::Push:
                followed.write(uc.reg_read(reg("RSP")) - 8, 8, to != nullptr && to->kind == Operand::Kind::Reg ? followed.of_register(to->reg) : std::nullopt);
                break;
            case Moves::Pop: {
                const std::uint64_t at = uc.reg_read(reg("RSP"));
                const std::optional<std::uint64_t> value = read_le(uc, at, 8);
                writes(value ? followed.of_memory(at, 8, *value) : std::nullopt);
                break;
            }
            case Moves::Arithmetic: {
                if (to == nullptr || to->kind != Operand::Kind::Reg || to->size < 4) {
                    writes(std::nullopt);
                    break;
                }
                const unsigned size = to->size;
                // (`imul r, x, n`: the product of the other two)
                const bool three = d.ops.size() == 3;
                const Operand* const other = three ? (d.ops[2] ? &*d.ops[2] : nullptr) : from;
                Value x = three ? (from != nullptr ? value_of(*from, size, next) : Value{}) : value_of(*to, size, next);
                Value y = other != nullptr ? value_of(*other, size, next) : Value{d.does == Op::ShiftLeft || d.does == Op::ShiftRight || d.does == Op::Add ? 1 : 0, std::nullopt, std::nullopt};
                const bool shifts = d.does == Op::ShiftLeft || d.does == Op::ShiftRight;
                if (!x.value || !y.value) {
                    writes(std::nullopt);
                    break;
                }
                if (shifts) y.value = *y.value & (size == 8 ? 63 : 31);
                if (x.from) {
                    x.from->done(d.does, d.less ? std::uint64_t{0} - *y.value : *y.value, size);
                    writes(std::move(x.from));
                } else if (y.from && !shifts) {
                    if (d.less) y.from->done(Op::Negate, 0, size);
                    y.from->done(d.does, *x.value, size);
                    writes(std::move(y.from));
                } else {
                    writes(std::nullopt);
                }
                break;
            }
            case Moves::SignExtendRax: {
                std::optional<guided::Origin> origin = followed.of_register("RAX");
                if (origin) origin->done(Op::SignExtend, 4, 8);
                followed.set("RAX", std::move(origin));
                break;
            }
            case Moves::Wide:
                followed.set("RAX", std::nullopt);
                followed.set("RDX", std::nullopt);
                break;
            case Moves::VectorLoad: followed.set_vector(d.vector, from != nullptr ? std::optional(address_of(uc, *from, next)) : std::nullopt); break;
            case Moves::VectorStore:
                if (to != nullptr) followed.write_vector(address_of(uc, *to, next), d.vector_size, d.vector);
                break;
            }
        };
        uc.hook_add_code(
            [&](core16::Uc& m, std::uint64_t address, std::uint32_t) {
                if (o.reach.insert(address).second) since_new = 0;
                else if (++since_new > kTraceIdle) m.emu_stop();
                const Decoded* d = decoded(address);
                last = d;
                if (!d) return;
                if (asked) {   // (back from a call: what it gave is an answer of the input's, where no function ran for it)
                    if (const auto& answered = made.answered(); answered.size() == *asked + 1)
                        followed.set("RAX", guided::Origin{guided::Origin::Kind::Answer, 0, answered.back().first, 8, {}, answered.back().second});
                    asked.reset();
                }
                const std::uint64_t next = address + d->size;
                if (o.branches.size() >= kMostBranches) return;   // (a long loop: nothing more is asked of it than where it gets to)
                bool taken = false;
                switch (d->what) {
                case Decoded::What::Decision: {
                    taken = condition(d->cc, m.reg_read(reg("RFLAGS")), m.reg_read(reg("RCX"))).value_or(false);
                    o.branches.push_back({address, taken, pending});
                    break;
                }
                case Decoded::What::Compare: {
                    pending.reset();
                    if (d->ops.empty() || !d->ops[0]) break;
                    guided::Compare c;
                    c.op = d->op;
                    const Operand& a = *d->ops[0];
                    const std::optional<Operand> b = d->ops.size() > 1 ? d->ops[1] : std::optional<Operand>(Operand{Operand::Kind::Imm, 0, "", 1});
                    if (!b) break;
                    c.size = a.size != 0 ? a.size : b->size != 0 ? b->size : 8;
                    Value av = value_of(a, c.size, next), bv = value_of(*b, c.size, next);
                    if (!av.value || !bv.value) break;
                    c.a = *av.value;
                    c.b = *bv.value;
                    c.a_at = av.at;
                    c.b_at = bv.at;
                    c.a_from = std::move(av.from);
                    c.b_from = std::move(bv.from);
                    pending = std::move(c);
                    break;
                }
                case Decoded::What::Call:
                    pending.reset();
                    followed.call();
                    asked = made.answered().size();
                    break;
                case Decoded::What::Other: pending.reset(); break;
                case Decoded::What::Load:
                case Decoded::What::Neutral: break;
                }
                move(*d, next, taken);
            },
            span.first, span.second - 1);
        t.faulted = made.run(kTraceSteps) == kFault;
        if (t.faulted && last != nullptr)   // the address the last instruction went to
            for (const std::optional<Operand>& op : last->ops)
                if (op && op->kind == Operand::Kind::Mem)
                    for (const std::string& r : {op->base, op->index})
                        if (!o.bad_pointer && !r.empty() && r != "RIP" && r != "RSP") o.bad_pointer = followed.of_register(r);
        o.answered = made.answered();
    } catch (const emulate::unicorn_uc::UcFault&) {   // (the machine could not be set up)
        return std::nullopt;
    }
    return t;
}

std::vector<Win64Lane::Vector> Win64Lane::guided_inputs(const Context& context, std::pair<std::uint64_t, std::uint64_t> span, std::span<const Vector> seeds) {
    if (!lane_common::guided_on()) return {};
    const guided::Machine machine{guided::ByteOrder::Little, 8};
    std::set<std::pair<std::uint64_t, bool>> edges;
    std::set<std::uint64_t> reach;
    const auto fresh = [&](const guided::Observation& o) {
        bool any = false;
        for (const guided::Branch& b : o.branches) any |= edges.emplace(b.address, b.taken).second;
        for (const std::uint64_t a : o.reach) any |= reach.insert(a).second;
        return any;
    };
    std::vector<guided::Seen> seen;
    std::vector<Vector> out;
    for (const Vector& v : seeds) {
        const std::optional<Trace> t = trace(context, span.first, span, v);
        if (!t) continue;
        fresh(t->observation);
        seen.push_back({to_guided(v), t->observation});
    }
    if (seen.empty()) return {};

    // 1. each case of a switch: a bound compared before an indirect jump, every value up to it in the place the value compared was
    const bool has_switch = [&] {
        thread_local platforms::DecoderSet decoders;
        ByteView code;
        for (const Image::Region& r : context.original.regions)
            if (span.first >= r.va && span.first < r.va + r.bytes.size())
                code = ByteView(r.bytes).subspan(static_cast<std::size_t>(span.first - r.va),
                                                 static_cast<std::size_t>(std::min<std::uint64_t>(span.second, r.va + r.bytes.size()) - span.first));
        for (const platforms::Insn& insn : decoders.get(platforms::Arch::X86, 64).disasm(code, span.first))
            if (insn.mnemonic == "jmp" && !insn.op_str.starts_with("0x")) return true;
        return false;
    }();
    if (has_switch) {
        int spent = 0;
        std::set<std::uint64_t> bounds;
        const std::size_t observed = seen.size();
        for (std::size_t s = 0; s < observed && spent < kSwitchRuns; ++s) {
            const guided::Input from = seen[s].input;
            const guided::Observation obs = seen[s].observation;
            for (const guided::Branch& b : obs.branches) {
                if (!b.compare || b.compare->op != guided::CompareOp::Other || b.compare->b < 2 || b.compare->b > kMostCases) continue;
                if (!bounds.insert(b.address).second) continue;
                const guided::Compare& c = *b.compare;
                std::vector<guided::Place> where = guided::places(from, obs, c, 0, c.a, c.size, machine);
                std::uint64_t delta = 0;   // (the value compared may be an argument less a constant: `sub ecx, 3 ; cmp ecx, 7`)
                if (where.empty())
                    for (std::size_t i = 0; i < from.args.size() && where.empty(); ++i)
                        if (((from.args[i] - c.a) & mask_of(c.size)) < 0x100) {
                            where.push_back({guided::PlaceKind::Arg, i, 0});
                            delta = from.args[i] - c.a;
                        }
                if (where.empty()) continue;
                for (std::uint64_t k = 0; k <= c.b && spent < kSwitchRuns; ++k) {
                    const guided::Input g = guided::put(from, where[0], k + delta, c.size, machine);
                    const Vector w = from_guided(g);
                    ++spent;
                    const std::optional<Trace> t = trace(context, span.first, span, w);
                    if (t && fresh(t->observation)) {
                        out.push_back(w);
                        seen.push_back({g, t->observation});
                    }
                }
            }
        }
    }

    // 2. each comparison before a jump turned the other way (verify/guided)
    const guided::Run run = [&](const guided::Input& in) -> std::optional<guided::Observation> {
        const std::optional<Trace> t = trace(context, span.first, span, from_guided(in));
        if (!t) return std::nullopt;
        return t->observation;
    };
    guided::Options options;
    options.budget = kGuidedRuns;
    options.keep = kGuidedKept;
    options.seed = span.first & 0xFFFF;
    options.machine = machine;
    options.observed = seen;
    options.pointers = {kScratchBase + 0x5000, kScratchBase + 0x2800};
    for (const guided::Input& g : guided::guided_inputs(run, {}, options)) out.push_back(from_guided(g));
    return out;
}

std::map<std::size_t, std::uint8_t> Win64Lane::narrow_parameters(std::string_view text, bool system_v) {
    std::map<std::size_t, std::uint8_t> out;
    const std::size_t brace = text.find("\n{"), close = brace == std::string_view::npos ? brace : text.rfind(')', brace);
    const std::size_t open = close == std::string_view::npos ? close : text.rfind('(', close);
    if (open == std::string_view::npos) return out;
    std::size_t number = 0, floating = 0;
    for (const std::string_view whole : text::split(text.substr(open + 1, close - open - 1), ',')) {
        const std::string_view one = text::trim(whole);
        const std::string_view type = one.substr(0, one.find_first_of(" *"));
        const bool plain = one.find_first_of("*[") == std::string_view::npos;
        if (system_v && plain && type.starts_with("float")) {
            ++floating;
            continue;
        }
        static constexpr std::string_view kOne[] = {"char", "bool", "int1", "uint1", "xunknown1"}, kTwo[] = {"int2", "uint2", "xunknown2"},
                                          kFour[] = {"int4", "uint4", "xunknown4"};
        if (plain && std::ranges::find(kOne, type) != std::end(kOne)) out[number] = 1;
        else if (plain && std::ranges::find(kTwo, type) != std::end(kTwo)) out[number] = 2;
        else if (plain && std::ranges::find(kFour, type) != std::end(kFour)) out[number] = 4;
        ++number;
    }
    return out;
}

bool Win64Lane::differs_by_place_alone(const Context& context, const Item& item, const Vector& v) {
    return std::ranges::any_of(kPlaces, [&](std::uint64_t place) { return differs_by_place(context, item, v, place); });
}

namespace {

// What a call was given, apart: `4007aaf0`, `1`, `stack`.
std::vector<std::string> parts(const std::string& call) {
    std::vector<std::string> out(1);
    for (const char c : call)
        if (c == '(' || c == ',' || c == ')') out.emplace_back();
        else out.back() += c;
    return out;
}

}  // namespace

compare::Fingerprint Win64Lane::less_its_garbage(const Context& context, const Item& item, const Vector& v, const compare::Fingerprint& first, compare::Fingerprint made) {
    // (more than one: a byte of the first may be what was there, by chance)
    static constexpr std::uint64_t kGarbage[] = {0x5B6D3A17C4E92F80, 0xA7C2951F386D5BE8, 0x3D19E8C6527BA450};
    if (first.truncated) return made;
    struct Other {
        compare::Fingerprint moved;
        Traced left;
    };
    std::vector<Other> others;
    Traced a, b;
    (void)fingerprint(context, item.va, v, false, item.result_kind, std::nullopt, &a);
    for (const std::uint64_t garbage : kGarbage) {
        Vector on = v;
        on.garbage = garbage;
        Other o;
        o.moved = fingerprint(context, item.va, on, false, item.result_kind, std::pair{item.va, item.end}, &o.left);
        bool decided = o.moved.exit != first.exit || o.moved.deps.size() != first.deps.size();   // (what it does, or whom it calls, is another thing altogether)
        for (std::size_t k = 0; k < first.deps.size() && !decided; ++k) {
            const std::vector<std::string> x = parts(first.deps[k]), y = parts(o.moved.deps[k]);
            decided = x.size() != y.size() || x[0] != y[0];
        }
        if (decided) {
            made = first;
            made.truncated = true;
            return made;
        }
        others.push_back(std::move(o));
    }
    if (made.exit != first.exit || made.deps.size() != first.deps.size()) return made;
    std::vector<std::string> deps = made.deps;
    for (std::size_t k = 0; k < first.deps.size(); ++k) {
        if (first.deps[k] == made.deps[k]) continue;
        const std::vector<std::string> x = parts(first.deps[k]), y = parts(made.deps[k]);
        if (x.size() != y.size() || x[0] != y[0]) return made;
        for (std::size_t n = 1; n < x.size(); ++n)
            if (x[n] != y[n] && std::ranges::all_of(others, [&](const Other& o) { return parts(o.moved.deps[k])[n] == x[n]; })) return made;
        deps[k] = first.deps[k];
    }
    if (first.ret != made.ret || first.writes != made.writes) (void)fingerprint(context, item.rebuilt_va, v, true, item.result_kind, std::nullopt, &b);
    if (first.ret != made.ret) {
        const auto given = [&](const auto& what) { return std::ranges::all_of(others, [&](const Other& o) { return what(o) == what(Other{first, a}); }); };
        if (given([](const Other& o) { return o.moved.ret; })) return made;
        if (a.low != b.low && given([](const Other& o) { return o.left.low; })) return made;   // (each of two words for itself)
        if (a.high != b.high && given([](const Other& o) { return o.left.high; })) return made;
    }
    if (first.writes != made.writes) {
        if (a.left.size() != b.left.size() || std::ranges::any_of(others, [&](const Other& o) { return o.left.left.size() != a.left.size(); })) return made;
        for (std::size_t at = 0; at < a.left.size(); ++at)
            if (a.left[at] != b.left[at] && std::ranges::all_of(others, [&](const Other& o) { return o.left.left[at] == a.left[at]; })) return made;
        for (const auto& [at, value] : b.elsewhere)
            if (!a.elsewhere.contains(at)) return made;
        for (const auto& [at, value] : a.elsewhere) {
            const auto there = b.elsewhere.find(at);
            if (there != b.elsewhere.end() && there->second == value) continue;
            const std::uint64_t differs = there == b.elsewhere.end() ? ~std::uint64_t{0} : there->second ^ value;
            std::uint64_t garbage = 0;
            for (const Other& o : others) {
                const auto another = o.left.elsewhere.find(at);
                garbage |= another == o.left.elsewhere.end() ? ~std::uint64_t{0} : another->second ^ value;
            }
            for (int k = 0; k < 64; k += 8)
                if ((differs >> k & 0xFF) != 0 && (garbage >> k & 0xFF) == 0) return made;
        }
    }
    made.deps = std::move(deps);
    made.ret = first.ret;
    made.writes = first.writes;
    return made;
}

compare::Fingerprint Win64Lane::less_its_place(const Context& context, const Item& item, const Vector& v, const compare::Fingerprint& first, compare::Fingerprint made) {
    if (first.exit != made.exit || first.truncated || first.deps.size() != made.deps.size()) return made;
    struct Moved {
        compare::Fingerprint original, rebuilt;
    };
    std::vector<Moved> moved;
    for (const std::uint64_t place : kPlaces) {
        Vector on = v;
        on.lower = place;
        Moved m{fingerprint(context, item.va, on, false, item.result_kind, std::pair{item.va, item.end}), fingerprint(context, item.rebuilt_va, on, true, item.result_kind)};
        if (m.original.exit == first.exit && m.rebuilt.exit == first.exit && m.original.deps.size() == first.deps.size() && m.rebuilt.deps.size() == first.deps.size()) moved.push_back(std::move(m));
    }
    for (std::size_t k = 0; k < first.deps.size(); ++k) {
        if (first.deps[k] == made.deps[k]) continue;
        const std::vector<std::string> a = parts(first.deps[k]), b = parts(made.deps[k]);
        if (a.size() != b.size() || a[0] != b[0]) return made;
        for (std::size_t n = 1; n < a.size(); ++n) {
            if (a[n] == b[n]) continue;
            bool a_moves = false, b_moves = false;
            for (const Moved& m : moved) {
                const std::vector<std::string> x = parts(m.original.deps[k]), y = parts(m.rebuilt.deps[k]);
                a_moves = a_moves || (x.size() == a.size() && x[0] == a[0] && x[n] != a[n]);
                b_moves = b_moves || (y.size() == b.size() && y[0] == b[0] && y[n] != b[n]);
            }
            if (!a_moves || !b_moves) return made;
        }
    }
    made.deps = first.deps;
    if (first.ret != made.ret && std::ranges::any_of(moved, [&](const Moved& m) { return m.original.ret != first.ret; }) &&
        std::ranges::any_of(moved, [&](const Moved& m) { return m.rebuilt.ret != made.ret; }))
        made.ret = first.ret;
    return made;
}

bool Win64Lane::differs_by_place(const Context& context, const Item& item, const Vector& v, std::uint64_t place) {
    Vector moved = v;
    moved.lower = place;
    const auto left = [&](bool rebuilt, const Vector& on) {
        Traced t;
        (void)fingerprint(context, rebuilt ? item.rebuilt_va : item.va, on, rebuilt, item.result_kind, std::nullopt, &t);
        return t;
    };
    const Traced a = left(false, v), b = left(true, v), a_moved = left(false, moved), b_moved = left(true, moved);
    if (a.left.size() != b.left.size() || a.left.size() != a_moved.left.size() || a.left.size() != b_moved.left.size()) return false;
    const auto word = [](const Traced& t, std::size_t at) {
        std::uint64_t w = 0;
        std::memcpy(&w, t.left.data() + at, std::min<std::size_t>(8, t.left.size() - at));
        return w;
    };
    for (std::size_t at = 0; at < a.left.size(); at += 8)
        if (const std::uint64_t x = word(a, at), y = word(b, at); x != y && (x == word(a_moved, at) || y == word(b_moved, at))) return false;
    const auto moves = [](const Traced& t, const Traced& other, std::uint64_t at) {
        const auto x = t.elsewhere.find(at), y = other.elsewhere.find(at);
        return x != t.elsewhere.end() && y != other.elsewhere.end() && x->second != y->second;
    };
    // (a place found by adding one in the frame to something else is another one too: as many such on both sides)
    const auto same = [&](const Traced& one, const Traced& one_moved, const Traced& two) {
        return std::ranges::all_of(one.elsewhere, [&](const auto& w) {
            const auto there = two.elsewhere.find(w.first);
            if (there == two.elsewhere.end()) return !one_moved.elsewhere.contains(w.first);
            return (there->second == w.second || (moves(a, a_moved, w.first) && moves(b, b_moved, w.first)));
        });
    };
    return a.elsewhere.size() == b.elsewhere.size() && same(a, a_moved, b) && same(b, b_moved, a);
}

std::string Win64Lane::difference_told(const Context& context, const Item& item, const Vector& v) {
    Traced a, b;
    const compare::Fingerprint fa = fingerprint(context, item.va, v, false, item.result_kind, std::pair{item.va, item.end}, &a);
    const compare::Fingerprint fb = fingerprint(context, item.rebuilt_va, v, true, item.result_kind, std::nullopt, &b);
    const auto side = [&](std::string_view name, const compare::Fingerprint& f, const Traced& t) {
        std::string out = std::format("  {}: {} {}", name, f.exit, t.fault);
        if (!t.saved.empty() && f.exit == compare::kExitReturned) out += " changed" + t.saved;
        for (std::size_t k = 0; k < f.deps.size() && k < 8; ++k) out += " | " + f.deps[k];
        return out + "\n";
    };
    std::string out = std::format("  input {}\n", vector_text(v)) + side("original", fa, a) + side(std::format("rebuilt (at {:x})", item.rebuilt_va), fb, b);
    // where the memory left differs, word by word: an address and what each side has there
    std::vector<std::pair<std::uint64_t, std::size_t>> spans = {{kScratchBase, kScratchSize}, {kTebBase, kTebSize + kPebSize}};
    for (const Image::Region& r : context.original.regions)
        if (r.writable) spans.emplace_back(r.va, r.bytes.size());
    std::size_t at = 0, told = 0;
    for (const auto& [va, size] : spans) {
        for (std::size_t o = 0; o < size && at + size <= std::min(a.left.size(), b.left.size()); o += 8) {
            std::uint64_t x = 0, y = 0;
            for (std::size_t k = 0; k < 8 && o + k < size; ++k) {
                x |= static_cast<std::uint64_t>(a.left[at + o + k]) << (8 * k);
                y |= static_cast<std::uint64_t>(b.left[at + o + k]) << (8 * k);
            }
            if (x != y && ++told <= 8) out += std::format("  at {:x}: {:x} vs {:x}\n", va + o, x, y);
        }
        at += size;
    }
    for (const auto& [at_, x] : a.elsewhere)
        if (const auto y = b.elsewhere.find(at_); (y == b.elsewhere.end() || y->second != x) && ++told <= 8)
            out += std::format("  at {:x}: {:x} vs {}\n", at_, x, y == b.elsewhere.end() ? std::string("unchanged") : std::format("{:x}", y->second));
    for (const auto& [at_, y] : b.elsewhere)
        if (!a.elsewhere.contains(at_) && ++told <= 8) out += std::format("  at {:x}: unchanged vs {:x}\n", at_, y);
    if (told > 8) out += std::format("  ... {} words differ\n", told);
    return out;
}

store::Judgement Win64Lane::judge_function(const Context& context, const Item& item) {
    compare::Fingerprint first;   // the original's, on the input being compared
    Vector last;   // the last input both sides ran on: of a function that differs, the one they differed on
    std::set<std::string> longer;                                       // the inputs both sides are given more instructions on
    std::map<std::string, std::vector<std::int64_t>> cut_off;           // an input the original was cut off on -> what it had reached
    std::set<std::int64_t> ended;                                       // what the runs that came to their end reached
    const store::Judgement made = lane_common::judged([&]() -> store::Judgement {
        const std::function<compare::Fingerprint(const Vector&)> original = [&](const Vector& v) {
            std::optional<std::string> key;
            const std::string input = vector_text(v);
            const std::uint64_t steps = longer.contains(input) ? kMoreSteps : kMaxSteps;
            if (context.sha) key = compare::cache_key_text(std::format("win64 {} {} {} {:x} {:x} {} {}| {}", kRev, *context.sha, context.facts, item.va, item.end, item.result_kind, steps == kMaxSteps ? "" : "more ", input));
            first = lane_common::remembered(context.fingerprints, key, [&] {
                compare::Fingerprint made = fingerprint(context, item.va, v, false, item.result_kind, std::pair{item.va, item.end}, nullptr, steps);
                if (made.exit == kFault) made.cov.clear();
                return made;
            });
            if (first.truncated) cut_off.insert_or_assign(input, first.cov);
            else if (first.exit == compare::kExitReturned || first.exit == compare::kExitNeverReturns) ended.insert(first.cov.begin(), first.cov.end());
            return first;
        };
        const std::function<compare::Fingerprint(const Vector&)> rebuilt = [&](const Vector& v) {
            last = v;
            // Where the original reaches for memory no program has (an address of -1), how far it got by then is its compiler's own affair: an
            // instruction that loads what is not used is left out by another. Such a run says nothing, and nothing of it counts as checked.
            if (first.exit == kFault) return first;
            compare::Fingerprint made = fingerprint(context, item.rebuilt_va, v, true, item.result_kind, std::nullopt, nullptr, longer.contains(vector_text(v)) ? kMoreSteps : kMaxSteps);
            // One compiler copies memory with one instruction, the other with a loop: a side cut off where the other came to its end is given more.
            constexpr std::uint64_t kLonger = 64 * kMaxSteps;
            if (const compare::Difference d = compare::first_difference(first, made); d == compare::Difference::Deps || d == compare::Difference::Ret) made = less_its_place(context, item, v, first, std::move(made));
            if (compare::first_difference(first, made) == compare::Difference::Writes && differs_by_place_alone(context, item, v)) made.writes = first.writes;
            if (compare::first_difference(first, made) != compare::Difference::None) made = less_its_garbage(context, item, v, first, std::move(made));
            // (cut off on both sides, the rebuilt one some calls earlier: its loop is some instructions longer)
            if (made.truncated && first.truncated && made.deps.size() < first.deps.size() && std::equal(made.deps.begin(), made.deps.end(), first.deps.begin()))
                made = fingerprint(context, item.rebuilt_va, v, true, item.result_kind, std::nullopt, nullptr, kLonger);
            if (made.truncated && !first.truncated) return fingerprint(context, item.rebuilt_va, v, true, item.result_kind, std::nullopt, nullptr, kLonger);
            if (first.truncated && !made.truncated) {
                const compare::Fingerprint whole = fingerprint(context, item.va, v, false, item.result_kind, std::nullopt, nullptr, kLonger);
                // (still going after all that, its calls being the rebuilt one's so far: a loop that does nothing is left out by one compiler and counted to its end
                // by the other. Nothing is known of this input but that; the function is as weakly checked as one cut off on both sides)
                const bool still_going = whole.truncated && compare::first_difference(whole, made) == compare::Difference::Exit;
                if (still_going || whole.exit == kFault || (!whole.truncated && compare::first_difference(whole, made) == compare::Difference::None)) made.exit = compare::kExitTruncated, made.truncated = true;
            }
            return made;
        };
        const std::vector<Vector> fixed = vectors();
        ByteView code;
        for (const Image::Region& r : context.original.regions)
            if (item.va >= r.va && item.va < r.va + r.bytes.size())
                code = ByteView(r.bytes).subspan(static_cast<std::size_t>(item.va - r.va), static_cast<std::size_t>(std::min<std::uint64_t>(item.end, r.va + r.bytes.size()) - item.va));
        thread_local platforms::DecoderSet decoders;
        const std::int64_t insns = reached_from_start(decoders.get(platforms::Arch::X86, 64).disasm(code, item.va), item.va);
        const auto judge = [&] { return compare::compare<Vector>(original, rebuilt, fixed, {}, {.insns = std::max<std::int64_t>(insns, 1), .cut_off_counts_for_new_code = true},
                                                                  [&](const std::set<std::int64_t>&, const std::set<std::int64_t>&) {
                                                                      std::vector<Vector> extra = directed(code, item.va);
                                                                      std::vector<Vector> seeds = fixed;
                                                                      seeds.insert(seeds.end(), extra.begin(), extra.end());
                                                                      for (Vector& v : guided_inputs(context, {item.va, item.end}, seeds)) extra.push_back(std::move(v));
                                                                      return extra;
                                                                  }); };
        compare::Outcome outcome = judge();
        // Loops that were cut off in code no run to its end got to: the few inputs that got to most of it are given more instructions, and the whole is judged again.
        if (outcome.verdict != store::Verdict::Divergent && outcome.limits.contains(store::WeakLimit::Truncated)) {
            std::set<std::int64_t> seen = ended;
            for (int n = 0; n < kMostLonger; ++n) {
                const auto adds = [&](const auto& run) { return std::ranges::count_if(run.second, [&](std::int64_t at) { return !seen.contains(at); }); };
                const auto best = std::ranges::max_element(cut_off, {}, adds);
                if (best == cut_off.end() || adds(*best) == 0) break;
                longer.insert(best->first);
                seen.insert(best->second.begin(), best->second.end());
            }
            if (!longer.empty()) outcome = judge();
        }
        return {outcome.verdict, outcome.reason, outcome.limit_codes(), outcome.detail};
    });
    if (made.verdict == store::Verdict::Divergent && env::flag("CB_WIN64_TRACE")) {   // (for the one looking into a verdict)
        const std::string told = difference_told(context, item, last);
        std::fputs(std::format("win64: {:x} {}: {}\n{}", item.va, made.reason, made.detail, told).c_str(), stderr);
    }
    return made;
}

// ---- the tools -----------------------------------------------------------------------------------------------------------------

std::optional<build::functions::X64Tools> Win64Lane::tools_in(const stdfs::path& folder) {
    std::error_code ec;
    const auto there = [&](const char* name) { return stdfs::is_regular_file(folder / name, ec); };
    if (there("cl.exe") && there("link.exe")) return build::functions::X64Tools{folder / "cl.exe", folder / "link.exe"};
    const std::string exe = sys::kWindows ? ".exe" : "";
    if (there(("clang" + exe).c_str()) && there(("lld-link" + exe).c_str()))
        return build::functions::X64Tools{folder / ("clang" + exe), folder / ("lld-link" + exe), true};
    return std::nullopt;
}

std::optional<build::functions::X64Tools> Win64Lane::find_tools(const std::vector<stdfs::path>& roots) {
    std::vector<stdfs::path> where = roots;
    if (where.empty()) {
        // (the Program Files folders the environment names; and the folder the locator's Visual Studio is in, which may be elsewhere)
        for (const char* name : {"ProgramFiles", "ProgramFiles(x86)"})
            if (const auto pf = env::get(name); pf && !pf->empty()) where.push_back(fs::from_text(*pf) / "Microsoft Visual Studio");
        if (const auto vs = tools::visual_studio()) where.push_back(vs->parent_path().parent_path());
    }
    // (versions compare as numbers, part by part: 14.51.36231 after 14.9)
    const auto parts = [](const std::string& v) {
        std::vector<long> out;
        for (std::string_view p : text::split(v, '.')) out.push_back(text::parse_int<long>(p).value_or(0));
        return out;
    };
    std::optional<build::functions::X64Tools> best;
    std::vector<long> best_version;
    std::error_code ec;
    for (const stdfs::path& root : where) {
        for (const auto& release : stdfs::directory_iterator(root, ec)) {
            for (const auto& edition : stdfs::directory_iterator(release.path(), ec)) {
                for (const auto& version : stdfs::directory_iterator(edition.path() / "VC" / "Tools" / "MSVC", ec)) {
                    const stdfs::path bin = version.path() / "bin" / "Hostx64" / "x64";
                    if (!stdfs::is_regular_file(bin / "cl.exe", ec) || !stdfs::is_regular_file(bin / "link.exe", ec)) continue;
                    const std::vector<long> v = parts(fs::to_text(version.path().filename()));
                    if (!best || v > best_version) {
                        best = build::functions::X64Tools{bin / "cl.exe", bin / "link.exe"};
                        best_version = v;
                    }
                }
            }
        }
    }
    if (!best && roots.empty()) {
        const auto clang = tools::on_path("clang"), link = tools::on_path("lld-link");
        if (clang && link) best = build::functions::X64Tools{*clang, *link, true};
    }
    return best;
}

std::optional<build::functions::X64Tools> Win64Lane::find_clang(const build::functions::X64Tools& tools) {
    if (tools.clang) return tools;
    // (<Visual Studio>/VC/Tools/MSVC/<version>/bin/Hostx64/x64/cl.exe; its clang is in VC/Tools/Llvm/x64/bin)
    stdfs::path folder = tools.cl;
    for (int up = 0; up < 6 && folder.has_parent_path(); ++up) folder = folder.parent_path();
    for (const stdfs::path& bin : {folder / "Llvm" / "x64" / "bin", folder / "Llvm" / "bin"})
        if (auto found = tools_in(bin); found && found->clang) return found;
    const auto clang = tools::on_path("clang"), link = tools::on_path("lld-link");
    if (clang && link) return build::functions::X64Tools{*clang, *link, true};
    return std::nullopt;
}

// ---- the kind ------------------------------------------------------------------------------------------------------------------

const std::string& Win64Lane::name() const {
    static const std::string kName = "win64";
    return kName;
}

reconstruct::KindTraits Win64Lane::traits() {
    reconstruct::KindTraits t;
    t.per_function = true;   // a verdict holds while the function and what it reaches are unchanged
    return t;
}

Profile Win64Lane::profile(const stdfs::path&) const {
    std::string settings = std::format("win64 rev {} compare {} options", kRev, compare::kRevision);
    for (const std::string& o : services_.clang ? build::functions::cflags_x64_clang() : build::functions::cflags_x64()) settings += " " + o;
    settings += " vectors";
    for (const Vector& v : vectors()) settings += " [" + vector_text(v) + "]";
    if (env::flag("CB_WIN64_TRACE")) settings += " traced";   // (judged anew, so that each difference is told)
    return {crypto::to_hex(crypto::sha1(as_bytes(settings))).substr(0, 12), settings};
}

std::unique_ptr<Prepared> Win64Lane::prepare(const stdfs::path& module_path, const stdfs::path& work) const {
    if (!services_.compilable) throw UsageError("the 64-bit lane has no way to make a module compilable");
    auto p = std::make_unique<PreparedX64>();
    p->module = services_.compilable(module_path, work);
    const translate::l2::Made& made = p->module.made;
    p->header = made.header();
    p->order = made.order();
    std::string all = p->header;
    for (const auto& [name, text] : made.texts()) p->texts[name] = text;
    for (const std::string& name : p->order)
        if (const auto text = p->texts.find(name); text != p->texts.end()) all += text->second;
    for (const auto& [va, name] : made.by_va()) p->key[name] = std::format("{:x}", va);
    const formats::pe::Image image = formats::pe::Image::open(module_path);
    for (const std::uint32_t rva : image.x64_function_starts()) p->all_keys.push_back(std::format("{:x}", image.header().image_base + rva));
    std::ranges::sort(p->all_keys);
    p->all_keys.erase(std::ranges::unique(p->all_keys).begin(), p->all_keys.end());
    p->sig = crypto::to_hex(crypto::sha1(as_bytes(all)));
    return p;
}

namespace {

// A build as its judge needs it: the rebuilt DLL, what the imports take and return, and where each function is in both images.
std::string handed_over(const std::optional<stdfs::path>& dll, const Win64Lane::Context& context, const std::map<std::string, Win64Lane::Item>& items) {
    jobs::TokenWriter out;
    out.text(dll ? fs::to_text(*dll) : std::string());
    out.integer(static_cast<std::int64_t>(context.argc.size()));
    for (const auto& [name, count] : context.argc) out.text(name).integer(count);
    out.integer(static_cast<std::int64_t>(context.pointer_results.size()));
    for (const std::string& name : context.pointer_results) out.text(name);
    out.integer(static_cast<std::int64_t>(context.syscall_argc.size()));
    for (const auto& [number, count] : context.syscall_argc) out.integer(number).integer(count);
    out.integer(static_cast<std::int64_t>(context.originals.size()));
    for (const auto& [rebuilt, original] : context.originals) out.integer(static_cast<std::int64_t>(rebuilt)).integer(static_cast<std::int64_t>(original));
    out.integer(static_cast<std::int64_t>(context.narrow.size()));
    for (const auto& [va, which] : context.narrow) {
        out.integer(static_cast<std::int64_t>(va)).integer(static_cast<std::int64_t>(which.size()));
        for (const auto& [k, bytes] : which) out.integer(static_cast<std::int64_t>(k)).integer(bytes);
    }
    out.integer(static_cast<std::int64_t>(items.size()));
    for (const auto& [name, item] : items) {
        out.text(name).text(item.key).integer(static_cast<std::int64_t>(item.va)).integer(static_cast<std::int64_t>(item.end))
            .integer(static_cast<std::int64_t>(item.rebuilt_va)).integer(item.result_kind);
    }
    return out.str();
}

// What the original's own code says of its functions, for the runs that answer a call in place of making it.
void described(Win64Lane::Context& context, const formats::pe::Image& image) {
    std::set<std::uint32_t> starts;
    for (const std::uint32_t rva : image.x64_function_starts()) starts.insert(rva);
    for (const auto& [rebuilt, original] : context.originals) starts.insert(static_cast<std::uint32_t>(original - context.original.base));
    std::vector<std::uint64_t> addresses;
    for (const auto& [rva, reads] : formats::pe_x64_arguments::read(image, starts)) {
        addresses.push_back(context.original.base + rva);
        formats::pe_x64_arguments::Arguments& kept = context.arguments.emplace(context.original.base + rva, reads).first->second;
        if (const auto narrow = context.narrow.find(context.original.base + rva); narrow != context.narrow.end())
            for (const auto& [k, bytes] : narrow->second) {
                const std::size_t registers = formats::pe_x64_arguments::integer_registers(kept.convention).size();
                if (k < registers) kept.integer[k] = std::min(kept.integer[k], bytes);
                else if (const auto on_stack = kept.stack.find(static_cast<std::uint32_t>(k)); on_stack != kept.stack.end()) on_stack->second = std::min(on_stack->second, bytes);
            }
    }
    for (const auto& [jump, places] : formats::pe_x64_flow::tables(image, starts))
        for (const std::uint32_t to : places) context.tables[context.original.base + jump].insert(context.original.base + to);
    Win64Lane::finish(context, addresses);
}

}  // namespace

Built Win64Lane::build(const Prepared& prepared, const stdfs::path& module_path, const stdfs::path& work) const {
    if (!services_.build_dll) throw UsageError("the 64-bit lane has no way to build the functions");
    const auto& p = static_cast<const PreparedX64&>(prepared);
    const decompile::c_text::ModuleX64& m = p.module;
    auto ctx = std::make_shared<Context>();
    ctx->original = read_image(module_path);
    const std::uint64_t base = (ctx->original.end + kRebuiltGap + 0xFFFF) & ~std::uint64_t{0xFFFF};
    const build::functions::BuiltPowerPc b = services_.build_dll(m, p.order, work, base);
    if (b.dll) ctx->rebuilt = read_image(*b.dll);
    ctx->sha = services_.content_sha ? services_.content_sha(module_path) : std::nullopt;
    ctx->fingerprints = services_.fingerprints;
    if (services_.import_argc)
        for (const auto& [slot, name] : ctx->original.slots)
            if (const std::optional<int> n = services_.import_argc(name)) ctx->argc[name] = *n;
    // the module's own system call stubs: each one's number, and the arguments its declaration gives it
    if (services_.import_argc) {
        const formats::pe::Image pe = formats::pe::Image::open(module_path);
        for (const formats::pe::Export& e : pe.exports()) {
            if (!e.name || (!e.name->starts_with("Nt") && !e.name->starts_with("Zw"))) continue;
            const std::optional<ByteView> code = pe.read_rva(e.rva, 32);
            if (!code) continue;
            const std::optional<std::uint32_t> number = decompile::c_text::system_call_number(*code);
            if (!number || ctx->syscall_argc.contains(*number)) continue;
            std::optional<int> n = services_.import_argc(*e.name);
            if (!n) n = services_.import_argc((e.name->starts_with("Nt") ? "Zw" : "Nt") + e.name->substr(2));
            if (n) ctx->syscall_argc[*number] = *n, ctx->declared_syscalls.insert(*number);
        }
    }
    if (services_.import_returns)
        for (const auto& [slot, name] : ctx->original.slots)
            if (const std::optional<std::string> t = services_.import_returns(name); t && is_pointer_type(*t)) ctx->pointer_results.insert(name);
    // where each function ends: at the next function the module states, or its image's end
    const formats::pe::Image image = formats::pe::Image::open(module_path);
    std::set<std::uint64_t> starts;
    for (const std::uint32_t rva : image.x64_function_starts()) starts.insert(image.header().image_base + rva);

    Built built;
    std::map<std::string, Item> items;
    built.calls_original = true;
    for (const auto& [name, why] : b.dropped) built.missing[name] = why;
    // (one the linker left out has no place, or the address 0)
    const auto in_build = [&](std::uint64_t at) { return ctx->rebuilt && at >= ctx->rebuilt->base && at < ctx->rebuilt->end; };
    // (a function the compiler refused has a stand-in that does nothing: a call of it runs the original's, as a call of any other does)
    for (const auto& [va, name] : m.made.by_va())
        if (const auto placed = b.where.find(name); placed != b.where.end() && in_build(placed->second)) ctx->originals[placed->second] = va;
    const auto result_kind = [&](const std::string& name) {
        return m.novalue.contains(name) ? kNoResult : m.four_bytes.contains(name) ? kLowFourBytes : m.floats.contains(name) ? kFloatFour : m.doubles.contains(name) ? kFloatEight : 0;
    };
    for (const auto& [va, name] : m.made.by_va()) {
        if (built.missing.contains(name)) continue;
        const auto placed = b.where.find(name);
        if (placed == b.where.end() || !in_build(placed->second)) {
            built.missing[name] = "not in the build";
            continue;
        }
        Item item;
        item.key = p.key.at(name);
        item.va = va;
        const auto next = starts.upper_bound(va);
        item.end = next != starts.end() ? *next : ctx->original.end;
        item.rebuilt_va = placed->second;
        item.result_kind = result_kind(name);
        built.items.push_back(name);
        items[name] = item;
    }
    for (const auto& [name, code] : b.objects) built.objects[name] = std::format("{} {}", code, result_kind(name));
    for (const auto& [va, name] : m.made.by_va())
        if (const auto text = p.texts.find(name); text != p.texts.end())
            if (auto narrow = narrow_parameters(text->second, m.system_v.contains(name)); !narrow.empty()) ctx->narrow.emplace(va, std::move(narrow));
    described(*ctx, image);
    built.handed = handed_over(b.dll, *ctx, items);
    built.judge = [ctx, items = std::move(items)](const std::string& name) { return judge_function(*ctx, items.at(name)); };
    return built;
}

Built Win64Lane::reopen(const std::string& handed, const stdfs::path& module_path) const {
    jobs::TokenReader in(handed);
    const auto address = [&in] { return static_cast<std::uint64_t>(in.integer()); };
    auto ctx = std::make_shared<Context>();
    ctx->original = read_image(module_path);
    if (const std::string dll = in.text(); !dll.empty()) ctx->rebuilt = read_image(fs::from_text(dll));
    ctx->sha = services_.content_sha ? services_.content_sha(module_path) : std::nullopt;
    ctx->fingerprints = services_.fingerprints;
    for (std::int64_t n = in.integer(); n > 0; --n) {
        const std::string name = in.text();
        ctx->argc[name] = static_cast<int>(in.integer());
    }
    for (std::int64_t n = in.integer(); n > 0; --n) ctx->pointer_results.insert(in.text());
    for (std::int64_t n = in.integer(); n > 0; --n) {
        const auto number = static_cast<std::uint32_t>(in.integer());
        ctx->syscall_argc[number] = static_cast<int>(in.integer());
        ctx->declared_syscalls.insert(number);   // (as worked out before)
    }
    for (std::int64_t n = in.integer(); n > 0; --n) {
        const std::uint64_t rebuilt = address();
        ctx->originals[rebuilt] = address();
    }
    for (std::int64_t n = in.integer(); n > 0; --n) {
        auto& which = ctx->narrow[address()];
        for (std::int64_t m = in.integer(); m > 0; --m) {
            const auto k = static_cast<std::size_t>(in.integer());
            which[k] = static_cast<std::uint8_t>(in.integer());
        }
    }
    described(*ctx, formats::pe::Image::open(module_path));
    Built built;
    built.calls_original = true;   // (as build() says: every other function is the original's)
    std::map<std::string, Item> items;
    for (std::int64_t n = in.integer(); n > 0; --n) {
        std::string name = in.text();
        Item item;
        item.key = in.text();
        item.va = address();
        item.end = address();
        item.rebuilt_va = address();
        item.result_kind = static_cast<int>(in.integer());
        built.items.push_back(name);
        items.emplace(std::move(name), std::move(item));
    }
    built.handed = handed;
    built.judge = [ctx, items = std::move(items)](const std::string& name) { return judge_function(*ctx, items.at(name)); };
    return built;
}

}  // namespace cb::verify::lanes
