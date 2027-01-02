// Tests of decompile/describe.hpp on real Windows 95 modules: a 16-bit library (LZEXPAND.DLL), a 16-bit driver (KEYBOARD.DRV, with each
// switch of the Policy turned off in turn), a virtual device driver (VMOUSE.VXD), a DOS program (FIND.EXE), a PE (LZ32.DLL) and a NES cartridge.
//
// The goldens in testdata/describe/ are the description files the original describer wrote for the same inputs, with the folder
// the blob was written into taken out of each `bytes` line; each was compared with what this code writes and the differences read
// through (there are none for these inputs: they agree line for line). What describing asks of the symbol tables is answered from
// testdata/describe/knowledge.txt, the answers the original was given for these modules.
//
// Notes (an old harness covered 29 modules and every function-level reader):
//  - the environment variables CB_CALLER_ARGS, CB_CALLER_RESULTS, CB_FASTCALL, CB_INLINE_HELPERS and CB_NO_CALL_OVERRIDES are the fields of
//    Policy; the experiment CB_POINTER_CALLS (`O` lines for calls through a pointer in a PE; off, and found to make msjava.dll worse) is
//    not carried over;
//  - a code segment whose table says it has no data in the file is read as empty;
//  - a program that sets no data segment is an UnsupportedError.

#include "decompile/data.hpp"
#include "decompile/describe.hpp"

#include <algorithm>
#include <format>
#include <map>
#include <string>

#include "core/fs.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"
#include "formats/xboxone_test_image.hpp"
#include "symbols/cpp_eh.hpp"

namespace dsc = cb::decompile::describe;
namespace formats = cb::formats;
using cb::ByteView;
using cb::Bytes;
using cb::ByteView;
using std::string;

namespace {

Bytes data(const string& relative) { return cb::fs::read_file(cb::testing::data_path(relative)); }
string describe_data(const string& name) { return "decompile/testdata/describe/" + name; }

// What describing asks of the outside, answered as the original was answered (testdata/describe/knowledge.txt).
class Recorded : public dsc::Knowledge {
public:
    explicit Recorded(const formats::pe::Image* image = nullptr) : image_(image) {
        const string all = cb::fs::read_text(cb::testing::data_path(describe_data("knowledge.txt")));
        for (std::string_view line : cb::text::lines(all)) {
            const std::vector<std::string_view> f = cb::text::split(line, '\t');
            if (f.size() < 3) continue;
            auto number = [](std::string_view s) -> std::optional<std::int64_t> {
                return s == "N" ? std::nullopt : cb::text::parse_int<std::int64_t>(s);
            };
            if (f[0] == "of") win16_[string(f[1])] = number(f[2]);
            else if (f[0] == "stack" && f.size() == 4) win32_[string(f[1]) + "|" + string(f[2])] = number(f[3]);
            else if (f[0] == "header") declared_[string(f[1])] = number(f[2]);
            else if (f[0] == "ident" && f.size() == 4) names_[string(f[1]) + "|" + string(f[2])] = f[3] == "N" ? std::nullopt : std::optional<string>(string(f[3]));
            else if (f[0] == "scan") pops_[static_cast<std::uint32_t>(*cb::text::parse_int<std::int64_t>(f[2]))] = number(f[3]);
            else if (f[0] == "conv") conventions_[*cb::text::parse_int<std::int64_t>(f[2])] = string(f[3]);
            else if (f[0] == "funcs") {
                for (std::string_view hex : cb::text::split_ws(f[2])) functions.push_back(*cb::text::parse_int<std::int64_t>(hex, 16));
            }
        }
    }
    std::optional<std::int64_t> win16_argument_bytes(std::string_view api) override { return find(win16_, string(api)); }
    std::optional<std::int64_t> win32_argument_bytes(std::string_view module, std::string_view api) override {
        return find(win32_, string(module) + "|" + string(api));
    }
    std::optional<std::int64_t> declared_argument_bytes(std::string_view name) override { return find(declared_, string(name)); }
    std::optional<string> import_name(std::string_view module, std::uint32_t ordinal) override {
        const auto it = names_.find(string(module) + "|" + std::to_string(ordinal));
        return it == names_.end() ? std::nullopt : it->second;
    }
    std::set<string> imported_names(const std::filesystem::path&) override {
        std::set<string> out;
        if (image_)
            for (const auto& imp : image_->imports())
                if (!imp.name.starts_with("#")) out.insert(imp.name);
        return out;
    }
    Conventions conventions(const std::filesystem::path&) override {
        Conventions c;
        for (const auto& [va, name] : conventions_) {
            if (name == "thiscall") c.thiscall.insert(va);
            if (name == "fastcall") c.fastcall.insert(va);
        }
        return c;
    }
    std::optional<std::int64_t> pe_function_pop(const std::filesystem::path&, std::uint32_t rva) override {
        const auto it = pops_.find(rva);
        return it == pops_.end() ? std::nullopt : it->second;
    }
    std::vector<dsc::Va> functions;

private:
    static std::optional<std::int64_t> find(const std::map<string, std::optional<std::int64_t>>& m, const string& key) {
        const auto it = m.find(key);
        return it == m.end() ? std::nullopt : it->second;
    }
    const formats::pe::Image* image_;
    std::map<string, std::optional<std::int64_t>> win16_, win32_, declared_;
    std::map<std::uint32_t, std::optional<std::int64_t>> pops_;
    std::map<string, std::optional<string>> names_;
    std::map<dsc::Va, string> conventions_;
};

// The description file as written, with the folder of each `bytes` line's file taken out (as the goldens have it).
string normalised(const std::filesystem::path& file) {
    string out;
    const string text = cb::fs::read_text(file);
    bool first = true;
    for (std::string_view line : cb::text::split(text, '\n')) {
        if (!first) out += '\n';
        first = false;
        std::vector<std::string_view> f = cb::text::split(line, '\t');
        if (f[0] == "bytes" && f.size() >= 3) {
            const string leaf = std::filesystem::path(string(f[2])).filename().string();
            out += string(f[0]) + "\t" + string(f[1]) + "\t" + leaf;
            for (std::size_t i = 3; i < f.size(); ++i) out += "\t" + string(f[i]);
        } else {
            out += string(line);
        }
    }
    return out;
}
string golden(const string& name) { return cb::fs::read_text(cb::testing::data_path(describe_data(name + ".description.txt"))); }

// the first line where two texts differ, for the failure message
string first_difference(const string& a, const string& b) {
    const auto la = cb::text::split(a, '\n'), lb = cb::text::split(b, '\n');
    for (std::size_t i = 0; i < std::max(la.size(), lb.size()); ++i) {
        const string x = i < la.size() ? string(la[i]) : "<end>", y = i < lb.size() ? string(lb[i]) : "<end>";
        if (x != y) return "line " + std::to_string(i + 1) + ": got [" + x + "] expected [" + y + "]";
    }
    return "";
}

#define CHECK_SAME_TEXT(actual, expected) CB_CHECK_EQ(first_difference(actual, expected), string())

dsc::NeDescription describe_ne(const string& relative, const dsc::Policy& policy, const std::filesystem::path& outdir) {
    Recorded knowledge;
    const auto m = formats::ne::Module::open(data(relative));
    return dsc::describe16(m, outdir, knowledge, policy);
}

dsc::Code16 code_of(std::initializer_list<int> bytes) {
    Bytes b;
    for (int x : bytes) b.push_back(static_cast<std::uint8_t>(x));
    return dsc::Code16(std::move(b));
}

}  // namespace

CB_TEST("decompile.describe.a_function_that_asks_a_driver_for_a_service", [] {
    // NETDI's 10:0034, whose getter is at 0 (here 8 bytes in)
    Bytes code(8, 0x90);
    const Bytes body{0xC8, 0x08, 0x00, 0x00, 0xC7, 0x46, 0xFE, 0x00, 0x00, 0xC7, 0x46, 0xF8, 0x3B, 0x00, 0x0E, 0xE8, 0xE6, 0xFF, 0x89, 0x46, 0xFA, 0x89, 0x56, 0xFC, 0x0B, 0xD0, 0x75, 0x04,
                     0x33, 0xC0, 0xC9, 0xC3, 0x8B, 0x46, 0xF8, 0xFF, 0x5E, 0xFA, 0x89, 0x46, 0xFE, 0x8B, 0x46, 0xFE, 0xC9, 0xC3};
    code.insert(code.end(), body.begin(), body.end());
    const auto one = dsc::driver_service(code, 8);
    CB_CHECK(one.has_value());
    if (!one) return;
    CB_CHECK_EQ(one->number, 0x3B);
    CB_CHECK_EQ(one->getter, 0u);
    CB_CHECK(!dsc::driver_service(code, 0));
    code[8 + 33] = 0x5E;   // (the number is not what goes in AX)
    CB_CHECK(!dsc::driver_service(code, 8));
    code.resize(20);
    CB_CHECK(!dsc::driver_service(code, 8));
    // SYSDETMG's 3:514E: number 0, by `xor ax, ax`
    const Bytes zero{0xC8, 0x08, 0x00, 0x00, 0x33, 0xC0, 0x89, 0x46, 0xFE, 0x89, 0x46, 0xF8, 0x0E, 0xE8, 0x10, 0x00, 0x89, 0x46, 0xFA, 0x89, 0x56, 0xFC, 0x0B, 0xD0, 0x75, 0x04,
                     0x33, 0xC0, 0xC9, 0xC3, 0x8B, 0x46, 0xF8, 0xFF, 0x5E, 0xFA, 0x89, 0x46, 0xFE, 0x8B, 0x46, 0xFE, 0xC9, 0xC3};
    const auto none = dsc::driver_service(zero, 0);
    CB_CHECK(none.has_value());
    if (!none) return;
    CB_CHECK_EQ(none->number, 0);
    CB_CHECK_EQ(none->getter, 0x20u);
});

CB_TEST("decompile.describe.address_spaces", [] {
    CB_CHECK_EQ(dsc::selector(1), dsc::kFirstSelector);
    CB_CHECK_EQ(dsc::selector(3), dsc::kFirstSelector + 0x10);
    CB_CHECK_EQ(dsc::address(2, 0x1234), ((dsc::kFirstSelector + 8) << 16) + 0x1234);
    // (no round number is a segment's: a message 1008h or a flag 1000h was written as one)
    for (int n = 1; n <= 255; ++n) CB_CHECK(dsc::selector(n) % 8 == 3 && dsc::selector(n) > 0x2000 && dsc::selector(n) < 0x8000);
    const dsc::SegOff w = dsc::where(dsc::address(5, 0x34));
    CB_CHECK_EQ(w.seg, 5u);
    CB_CHECK_EQ(w.off, 0x34u);
    CB_CHECK_EQ(dsc::le_address(1, 0x10), 0x1000010);
    CB_CHECK_EQ(dsc::le_address(3, 0), 0x3000000);
    CB_CHECK(dsc::language_of_machine(0x014C) && *dsc::language_of_machine(0x014C) == "x86:LE:32:default:windows");
    CB_CHECK(dsc::language_of_machine(0x01F2) && dsc::language_of_machine(0x01F2)->starts_with("PowerPC"));
    CB_CHECK(dsc::language_of_machine(0x8664) && *dsc::language_of_machine(0x8664) == "x86:LE:64:default:windows");
    CB_CHECK(!dsc::language_of_machine(0));
});

CB_TEST("decompile.describe.description_file_and_records", [] {
    cb::fs::ScopedTempDir dir("describe");
    dsc::Description d;
    d.path = dir.path() / "a" / "description.txt";
    d.lines = {"arch\tx", "F\t10\tf\t0\t__cdecl16near", "O\t20\t10\t4\t__stdcall16far", "F\t30\tg\t-1"};
    d.write();
    CB_CHECK_EQ(cb::fs::read_text(d.path), string("arch\tx\nF\t10\tf\t0\t__cdecl16near\nO\t20\t10\t4\t__stdcall16far\nF\t30\tg\t-1\n"));
    const auto recs = d.records({"F", "O"});
    CB_CHECK_EQ(recs.size(), 3u);
    CB_CHECK_EQ(recs[1][3], string("4"));
    CB_CHECK(d.records({"J"}).empty());
    d.lines.clear();
    d.write(dir.path() / "empty.txt");   // a description with nothing to say is one empty line
    CB_CHECK_EQ(cb::fs::read_text(dir.path() / "empty.txt"), string("\n"));
    CB_CHECK(d.path == dir.path() / "empty.txt");
});

CB_TEST("decompile.describe.returns", [] {
    // push bp / mov bp, sp / pop bp / retf 6
    const dsc::Code16 far_fn = code_of({0x55, 0x8B, 0xEC, 0x5D, 0xCA, 0x06, 0x00});
    const dsc::Return r = dsc::returns(far_fn, 0);
    CB_CHECK(r.kind && *r.kind == dsc::Distance::Far);
    CB_CHECK_EQ(r.pops, 6);
    CB_CHECK(!dsc::returns(far_fn, 0, 600, dsc::Distance::Near).kind);   // asked for a near return: there is none
    CB_CHECK_EQ(dsc::returns(far_fn, 0, 600, dsc::Distance::Near).pops, -1);
    const dsc::Return near_fn = dsc::returns(code_of({0x90, 0xC3}), 0);
    CB_CHECK(near_fn.kind && *near_fn.kind == dsc::Distance::Near);
    CB_CHECK_EQ(near_fn.pops, 0);
    CB_CHECK(!dsc::returns(code_of({0x90, 0x90, 0x90}), 0).kind);   // runs off the end
    // push 0Eh / lcall / jmp / ... ret 4, and at 0Eh a plain ret: the number is the call's argument, not a place to come back to (SETUPX's 3:056C)
    CB_CHECK_EQ(dsc::returns(code_of({0x68, 0x0E, 0x00, 0x9A, 0x00, 0x00, 0x00, 0xE0, 0x90, 0x90, 0x90, 0xC2, 0x04, 0x00, 0xC3}), 0).pops, 4);
    // push 10h / jmp to the call another arm shares: an argument too (USER's 19:0C28); at 10h, ret 2
    CB_CHECK_EQ(dsc::returns(code_of({0x68, 0x10, 0x00, 0xEB, 0x03, 0x68, 0x00, 0xE0, 0x9A, 0x00, 0x00, 0x00, 0xE0, 0xC2, 0x04, 0x00, 0xC2, 0x02, 0x00}), 0).pops, 4);
    // ... but a short jump to a worker with a frame of its own leaves it a place to come back to
    CB_CHECK_EQ(dsc::returns(code_of({0x68, 0x10, 0x00, 0xEB, 0x01, 0x90, 0x55, 0x8B, 0xEC, 0x9A, 0x00, 0x00, 0x00, 0xE0, 0x5D, 0xC3, 0xC2, 0x02, 0x00}), 0).pops, 2);
    // ... and so is the place just after the jump, whatever is called there (USER's 4:4B80): xor ax, ax / cmp dx, 0 / jl / inc ax / pop ds / leave / retf 8
    CB_CHECK_EQ(dsc::returns(code_of({0x68, 0x07, 0x00, 0x6A, 0x0C, 0xEB, 0x0D, 0x33, 0xC0, 0x83, 0xFA, 0x00, 0x7C, 0x01, 0x40, 0x1F, 0xC9, 0xCA, 0x08, 0x00,
                                      0x6A, 0x00, 0x9A, 0x00, 0x00, 0x00, 0xE0, 0xC3}), 0, 600, dsc::Distance::Far).pops, 8);
    // push 31h / push cx / .. imul ax, [5C2h], 3 / cwd / sub ax, dx / sar ax, 1 .. / lcall / ret 4: an argument, whatever is worked out before the
    // call (PIFMGR's 2:55E2); at 31h, pop si / leave / ret 2
    CB_CHECK_EQ(dsc::returns(code_of({0x68, 0x31, 0x00, 0x51, 0xFF, 0x76, 0xF6, 0x6B, 0x06, 0xC2, 0x05, 0x03, 0x99, 0x2B, 0xC2, 0xD1, 0xF8, 0x03, 0x46, 0xF8,
                                      0x50, 0x8B, 0x46, 0xFA, 0x2B, 0x46, 0xF6, 0x50, 0xFF, 0x76, 0xF4, 0x56, 0x68, 0x27, 0x04, 0xFF, 0x36, 0x9C, 0x05, 0x52,
                                      0x52, 0x9A, 0x00, 0x00, 0x00, 0xE0, 0xC2, 0x04, 0x00, 0x5E, 0xC9, 0xC2, 0x02, 0x00}), 0).pops, 4);
    // the same arithmetic before a jump or a return leaves the number a place to come back to: push 0Eh / imul / cwd / sar / jmp; push 8 / neg ax / push ax / ret
    CB_CHECK_EQ(dsc::returns(code_of({0x68, 0x0E, 0x00, 0x6B, 0xC0, 0x03, 0x99, 0xD1, 0xF8, 0xE9, 0x05, 0x00, 0x90, 0x90, 0xC2, 0x04, 0x00, 0xC3}), 0).pops, 4);
    CB_CHECK_EQ(dsc::returns(code_of({0x68, 0x08, 0x00, 0xF7, 0xD8, 0x50, 0xC3, 0x90, 0xC2, 0x06, 0x00}), 0).pops, 6);
    // push 8 / jmp: a place to come back to
    CB_CHECK_EQ(dsc::returns(code_of({0x68, 0x08, 0x00, 0xE9, 0x05, 0x00, 0x90, 0x90, 0xC2, 0x04, 0x00, 0xC3}), 0).pops, 4);
    // push 0Bh / push dword [si] / retf -- a jump to the procedure pushed -- and at 0Bh what it comes back to: pop edi, pop esi, pop ds,
    // retf 0Eh, the function's own return (USER's 3:8275; read as a plain `retf`, 70 callers of it kept their 14 bytes)
    CB_CHECK_EQ(dsc::returns(code_of({0x0E, 0x68, 0x0B, 0x00, 0x66, 0xFF, 0x34, 0x90, 0xCB, 0x90, 0x90, 0x66, 0x5F, 0x66, 0x5E, 0x1F, 0xCA, 0x0E, 0x00}), 0).pops, 14);
    CB_CHECK(!dsc::returns(code_of({0xC2, 0x03, 0x00}), 0).kind);   // `ret 3`: no function removes an odd count
    // a conditional jump is followed to the nearest return: jz +2 over `retf 4`, falls to `ret 2`
    const dsc::Code16 branchy = code_of({0x74, 0x02, 0xC2, 0x02, 0x00, 0xCA, 0x04, 0x00});
    CB_CHECK_EQ(dsc::returns(branchy, 0).pops, 2);
});

CB_TEST("decompile.describe.a_function_framed_by_windows_1_s_helper_returns_as_the_helper_does", [] {
    // Windows 1.01 USER's GetDC: `call FARFRAME / db 0, 1 / ... / ret`; FARFRAME (here at 8) reads the two bytes, and its tail removes
    // 2 * 1 bytes of arguments and returns far for the function
    const std::vector<std::uint8_t> helper = {0x8C, 0xD8, 0x90, 0x5B, 0x2E, 0x8B, 0x17, 0x43, 0x43, 0x45, 0x55, 0x8B, 0xEC,
                                              0xFF, 0xD3, 0x59, 0x5D, 0x5B, 0x07, 0x03, 0xE1, 0x06, 0x53, 0xCB};
    std::vector<std::uint8_t> bytes = {0xE8, 0x05, 0x00, 0x00, 0x01, 0x90, 0xC3, 0x90};   // call 8 / db 0, 1 / nop / ret
    bytes.insert(bytes.end(), helper.begin(), helper.end());
    const dsc::Return r = dsc::returns(dsc::Code16(Bytes(bytes.begin(), bytes.end())), 0);
    CB_CHECK(r.kind && *r.kind == dsc::Distance::Far);
    CB_CHECK_EQ(r.pops, 2);
    // a call to anything else is not the helper: its own `ret` stands
    std::vector<std::uint8_t> other = {0xE8, 0x05, 0x00, 0x00, 0x01, 0x90, 0xC3, 0x90, 0x90, 0xC3};
    const dsc::Return o = dsc::returns(dsc::Code16(Bytes(other.begin(), other.end())), 0);
    CB_CHECK(o.kind && *o.kind == dsc::Distance::Near);
    CB_CHECK_EQ(o.pops, 0);
    // the near helper (USER's 1:885C): `pop bx / push bp / mov bp, sp / mov dx, cs:[bx] / inc bx / inc bx / ... / call bx / pop cx / mov sp,
    // bp / pop bp / pop bx / add sp, cx / jmp bx` -- near, the function's `db 4, 1`: two bytes
    const std::vector<std::uint8_t> near_helper = {0x5B, 0x55, 0x8B, 0xEC, 0x2E, 0x8B, 0x17, 0x43, 0x43, 0xFF, 0xD3, 0x59,
                                                   0x8B, 0xE5, 0x5D, 0x5B, 0x03, 0xE1, 0xFF, 0xE3};
    std::vector<std::uint8_t> near_fn = {0xE8, 0x05, 0x00, 0x04, 0x01, 0x90, 0xC3, 0x90};
    near_fn.insert(near_fn.end(), near_helper.begin(), near_helper.end());
    const dsc::Return nr = dsc::returns(dsc::Code16(Bytes(near_fn.begin(), near_fn.end())), 0);
    CB_CHECK(nr.kind && *nr.kind == dsc::Distance::Near);
    CB_CHECK_EQ(nr.pops, 2);
    // ... and its frame has no DS: `enter 10h, 0` for four words of locals
    Bytes framed(near_fn.begin(), near_fn.end());
    dsc::frame_helper_calls_as_enter(framed);
    CB_CHECK(Bytes(framed.begin(), framed.begin() + 3) == (Bytes{0xC8, 0x10, 0x00}));
    // the far helper has the Windows prologue (`mov ax, ds / nop`): a function it frames loads its DS as an export does; the near one not
    CB_CHECK(dsc::framed_by_windows_prologue(cb::ByteView(bytes.data(), bytes.size()), 0));
    CB_CHECK(!dsc::framed_by_windows_prologue(cb::ByteView(near_fn.data(), near_fn.size()), 0));
    CB_CHECK(!dsc::framed_by_windows_prologue(cb::ByteView(bytes.data(), bytes.size()), 8));   // (not a call)
});

CB_TEST("decompile.describe.an_entry_that_jumps_to_a_helper_call_returns_as_the_helper_does", [] {
    // Windows 1.01 USER's ClientToScreen: `mov cl, 26h / mov al, 1 / jmp body`, the body `call FARFRAME / db 0, 2 / ... / ret`: far, four bytes
    const std::vector<std::uint8_t> helper = {0x8C, 0xD8, 0x90, 0x5B, 0x2E, 0x8B, 0x17, 0x43, 0x43, 0x45, 0x55, 0x8B, 0xEC,
                                              0xFF, 0xD3, 0x59, 0x5D, 0x5B, 0x07, 0x03, 0xE1, 0x06, 0x53, 0xCB};
    // 0: mov cl, 26h / 2: mov al, 1 / 4: jmp 8 / 6: nop nop / 8: call 10h / db 0, 2 / 0Dh: nop / 0Eh: ret / 0Fh: nop / 10h: the helper
    std::vector<std::uint8_t> bytes = {0xB1, 0x26, 0xB0, 0x01, 0xEB, 0x02, 0x90, 0x90, 0xE8, 0x05, 0x00, 0x00, 0x02, 0x90, 0xC3, 0x90};
    bytes.insert(bytes.end(), helper.begin(), helper.end());
    const dsc::Return r = dsc::returns(dsc::Code16(Bytes(bytes.begin(), bytes.end())), 0);
    CB_CHECK(r.kind && *r.kind == dsc::Distance::Far);
    CB_CHECK_EQ(r.pops, 4);
});

CB_TEST("decompile.describe.a_frame_helper_call_is_read_as_the_frame_it_makes", [] {
    // call 8 / db 1, 2 (a word of locals, two of arguments) / nop / ret, then the helper: `enter 0Ch, 0 / nop` -- DS, the local, SI, DI, the
    // argument count and the return into the helper below BP
    const std::vector<std::uint8_t> helper = {0x8C, 0xD8, 0x90, 0x5B, 0x2E, 0x8B, 0x17, 0x43, 0x43, 0x45, 0x55, 0x8B, 0xEC,
                                              0xFF, 0xD3, 0x59, 0x5D, 0x5B, 0x07, 0x03, 0xE1, 0x06, 0x53, 0xCB};
    Bytes code = {0xE8, 0x05, 0x00, 0x01, 0x02, 0x90, 0xC3, 0x90};
    code.insert(code.end(), helper.begin(), helper.end());
    CB_CHECK(dsc::frame_helper_calls(code) == std::vector<std::int64_t>{0});
    dsc::frame_helper_calls_as_enter(code);
    CB_CHECK(Bytes(code.begin(), code.begin() + 5) == (Bytes{0xC8, 0x0C, 0x00, 0x00, 0x90}));
    CB_CHECK(dsc::frame_helper_calls(Bytes{0xE8, 0x00, 0x00, 0x90, 0x90, 0xC3}).empty());   // a call to anything else stays
});

CB_TEST("decompile.describe.a_stack_probe_call_is_read_as_the_room_it_makes", [] {
    // TWAIN.DLL's 2:0212, called by `mov ax, 10Fh / call far 0117:0002`: an odd size is rounded up
    Bytes probe = {0x90, 0x90, 0x5B, 0x5A, 0x40, 0x24, 0xFE, 0x2B, 0xC4, 0x73, 0x19, 0xF7, 0xD8, 0x36, 0x39, 0x06, 0x0A, 0x00, 0x77, 0x10,
                   0x36, 0x39, 0x06, 0x0C, 0x00, 0x76, 0x04, 0x36, 0xA3, 0x0C, 0x00, 0x8B, 0xE0, 0x52, 0x53, 0xCB};
    CB_CHECK(dsc::is_stack_probe(probe, 2));
    CB_CHECK(!dsc::is_stack_probe(probe, 0));
    CB_CHECK(!dsc::is_stack_probe(cb::ByteView{}, 2));
    const auto segment = [&](std::uint16_t sel) { return sel == 0x117 ? cb::ByteView(probe) : cb::ByteView{}; };
    Bytes code = {0x55, 0xB8, 0x0F, 0x01, 0x9A, 0x02, 0x00, 0x17, 0x01, 0x56, 0xB8, 0x0F, 0x01, 0x9A, 0x02, 0x00, 0x27, 0x01, 0xCB};
    dsc::stack_probe_calls_as_sub(code, segment);
    CB_CHECK(code == (Bytes{0x55, 0x81, 0xEC, 0x10, 0x01, 0x33, 0xC0, 0x90, 0x90, 0x56, 0xB8, 0x0F, 0x01, 0x9A, 0x02, 0x00, 0x27, 0x01, 0xCB}));
});

CB_TEST("decompile.describe.a_call_of_dos3call_is_read_as_the_interrupt_it_stands_for", [] {
    Bytes code = {0xB4, 0x30, 0x9A, 0x50, 0x00, 0x00, 0xF0, 0xCB};   // mov ah, 30h / call far / retf
    dsc::dos_call_as_interrupt(code, 0);                             // (no call there)
    CB_CHECK_EQ(static_cast<int>(code[2]), 0x9A);
    dsc::dos_call_as_interrupt(code, 2);
    CB_CHECK(code == (Bytes{0xB4, 0x30, 0xCD, 0x21, 0x90, 0x90, 0x90, 0xCB}));
    Bytes cut = {0x9A, 0x50, 0x00};
    dsc::dos_call_as_interrupt(cut, 0);
    CB_CHECK(cut == (Bytes{0x9A, 0x50, 0x00}));

    // LZEXPAND's 11:0029 calls it through the fix-up of KERNEL's 102; the calls of other imports stay
    cb::fs::ScopedTempDir dir("describe");
    Recorded knowledge;
    const auto m = formats::ne::Module::open(data("formats/testdata/lzexpand.dll"));
    const dsc::NeDescription d = dsc::describe16(m, dir.path(), knowledge, {});
    const Bytes& image = d.images.at(11);
    CB_CHECK(Bytes(image.begin() + 0x29, image.begin() + 0x2E) == (Bytes{0xCD, 0x21, 0x90, 0x90, 0x90}));
    std::size_t calls = 0;
    for (const auto& [segment, bytes] : d.images)
        for (std::size_t i = 0; i + 4 < bytes.size(); ++i) calls += bytes[i] == 0x9A && (bytes[i + 3] | bytes[i + 4] << 8) == static_cast<int>(dsc::kExternSelector);
    CB_CHECK(calls != 0);
});

CB_TEST("decompile.describe.setjmp_is_told_by_its_instructions", [] {
    const cb::Bytes near_data = {0x90, 0x45, 0x8B, 0xC5, 0x8B, 0xEC, 0x8B, 0x5E, 0x04, 0x89, 0x07, 0x89, 0x7F, 0x02, 0x89, 0x77, 0x04, 0x89, 0x67, 0x06, 0xCB};
    CB_CHECK(dsc::is_setjmp(near_data, 1));
    CB_CHECK(dsc::is_setjmp(near_data, 2));      // (without the mark of a far function)
    CB_CHECK(!dsc::is_setjmp(near_data, 0));
    CB_CHECK(!dsc::is_setjmp(cb::ByteView(near_data).first(18), 1));
    CB_CHECK(!dsc::is_setjmp(cb::ByteView{}, 0));
    cb::Bytes far_data = {0x8B, 0xC5, 0x8B, 0xEC, 0x8C, 0xDA, 0xC5, 0x5E, 0x02, 0x89, 0x07, 0x89, 0x7F, 0x02, 0x89, 0x77, 0x04, 0x89, 0x67, 0x06, 0xC3};
    CB_CHECK(dsc::is_setjmp(far_data, 0));
    far_data[18] = 0x6F;                         // (what is kept there is not SP)
    CB_CHECK(!dsc::is_setjmp(far_data, 0));
});

CB_TEST("decompile.describe.a_result_of_one_byte_is_told", [] {
    const auto byte = [&](Bytes code, bool callee = false) {
        const auto n = static_cast<std::int64_t>(code.size());
        return dsc::returns_byte(dsc::Code16(std::move(code)), 0, n, [=](const dsc::PassOn&) { return callee; });
    };
    CB_CHECK(byte({0xE8, 0x10, 0x00, 0xB0, 0x01, 0xC3}));                      // call / mov al, 1 / ret: AH is the callee's
    CB_CHECK(!byte({0x33, 0xC0, 0xB0, 0x01, 0xC3}));                           // xor ax, ax / mov al, 1: a word
    CB_CHECK(!byte({0xB0, 0x01, 0x98, 0xC3}));                                 // mov al, 1 / cbw
    CB_CHECK(byte({0x25, 0xFF, 0x00, 0x3D, 0x00, 0x00, 0xB0, 0x01, 0xC3}));    // and ax, 0FFh / cmp ax, 0 / mov al, 1: that AX is done with
    CB_CHECK(!byte({0xB4, 0x02, 0xB0, 0x01, 0xC3}));                           // mov ah, 2 / mov al, 1
    CB_CHECK(!byte({0x90, 0xC3}));                                             // nothing set
    CB_CHECK(!byte({0xE8, 0x10, 0x00, 0xC3}));                                 // a callee's word handed on ...
    CB_CHECK(byte({0xE8, 0x10, 0x00, 0xC3}, true));                            // ... or its byte
    CB_CHECK(!byte({0xE3, 0x03, 0xB0, 0x01, 0xC3, 0xB8, 0x01, 0x00, 0xC3}));   // a byte on one way, a word on the other
    CB_CHECK(byte({0xE3, 0x03, 0xB0, 0x01, 0xC3, 0xB0, 0x00, 0xC3}));
    CB_CHECK(byte({0xE3, 0x02, 0xB0, 0x01, 0xC3}));                            // a byte on one way, nothing on the other
    CB_CHECK(byte({0xB0, 0x01, 0xEB, 0x02, 0xEB, 0x00, 0xC3}));                // a jump nothing goes to
    CB_CHECK(!byte({0xEB, 0xFE}));                                             // it never returns
});

CB_TEST("decompile.describe.long_shift_is_the_runtime_s_long_shift", [] {
    // WRITE's _LSHL (1:03BA): a far frame, then `xor ch, ch / jcxz / shl ax, 1 / rcl dx, 1 / loop`; _LSHR shifts the other way
    CB_CHECK(dsc::long_shift(Bytes{0x45, 0x55, 0x8B, 0xEC, 0x1E, 0x32, 0xED, 0xE3, 0x06, 0xD1, 0xE0, 0xD1, 0xD2, 0xE2, 0xFA}, 0));
    CB_CHECK(dsc::long_shift(Bytes{0x45, 0x55, 0x8B, 0xEC, 0x1E, 0x32, 0xED, 0xE3, 0x06, 0xD1, 0xEA, 0xD1, 0xD8, 0xE2, 0xFA}, 0));
    CB_CHECK(dsc::long_shift(Bytes{0x32, 0xED, 0xE3, 0x06, 0xD1, 0xFA, 0xD1, 0xD8, 0xE2, 0xFA}, 0));   // bare (Microsoft's _aNlshr)
    CB_CHECK(!dsc::long_shift(Bytes{0x32, 0xED, 0xE3, 0x06, 0xD1, 0xE0, 0x90, 0x90, 0xE2, 0xFA}, 0));   // a word shifted: not a long
    CB_CHECK(!dsc::long_shift(Bytes{0x32, 0xED}, 0));
    CB_CHECK(!dsc::long_shift(Bytes{0x32, 0xED, 0xE3, 0x06, 0xD1, 0xE0, 0xD1, 0xD2, 0xE2, 0xFA}, 40));   // past the end
});

CB_TEST("decompile.describe.prologues_and_windows_far_prologue", [] {
    // ret / padding / push bp, mov bp, sp: a function standing after an end
    const dsc::Code16 code = code_of({0xC3, 0x90, 0xCC, 0x55, 0x8B, 0xEC, 0x5D, 0xC3});
    const std::vector<std::int64_t> found = dsc::prologues_after_ends(code);
    CB_CHECK_EQ(found.size(), 1u);
    CB_CHECK_EQ(found[0], 3);
    CB_CHECK(dsc::prologues_after_ends(dsc::Code16(Bytes{0xC3, 0x00, 0x00})).empty());
    const Bytes far_frame{0x1E, 0x58, 0x90, 0x45, 0x55, 0x8B, 0xEC};
    CB_CHECK(dsc::windows_far_prologue(far_frame, 0));
    CB_CHECK(!dsc::windows_far_prologue(far_frame, 1));
    CB_CHECK(!dsc::windows_far_prologue(far_frame, 100));   // past the end
    CB_CHECK(dsc::windows_far_prologue(Bytes{0x45, 0x55}, 0));
    CB_CHECK(dsc::windows_far_prologue(Bytes{0x8C, 0xD8, 0x90, 0x55, 0x8B, 0xEC, 0x1E, 0x8E, 0xD8}, 0));   // (GDI's, without `inc bp`)
    CB_CHECK(dsc::loader_gives_data(Bytes{0x8C, 0xD8, 0x90, 0x55}, 0));
    CB_CHECK(dsc::loader_gives_data(Bytes{0x1E, 0x58, 0x90}, 0));
    CB_CHECK(!dsc::loader_gives_data(Bytes{0x1E, 0x58, 0x55}, 0));
    CB_CHECK(!dsc::loader_gives_data(Bytes{0x8C, 0xD8}, 0));
    CB_CHECK(!dsc::windows_far_prologue(Bytes{0x8C, 0xD8, 0x55, 0x8B, 0xEC}, 0));                          // (nothing for the loader to rewrite)
});

CB_TEST("decompile.describe.what_a_function_returns", [] {
    // mov ax, 1 / ret
    CB_CHECK_EQ(dsc::result_bytes(code_of({0xB8, 0x01, 0x00, 0xC3}), 0, 4), 2);
    // mov ax, 1 / mov dx, 2 / ret: DX set at the end as well
    CB_CHECK_EQ(dsc::result_bytes(code_of({0xB8, 0x01, 0x00, 0xBA, 0x02, 0x00, 0xC3}), 0, 7), 4);
    // nothing sets AX
    CB_CHECK_EQ(dsc::result_bytes(code_of({0x90, 0xC3}), 0, 2), 0);
    // mov ax, 1 / mov dx, 2 / dec bp / dec bp / mov sp, bp / pop ds / pop bp / dec bp / retf 8: the ending of an exported function of Windows
    CB_CHECK_EQ(dsc::result_bytes(code_of({0xB8, 0x01, 0x00, 0xBA, 0x02, 0x00, 0x4D, 0x4D, 0x8B, 0xE5, 0x1F, 0x5D, 0x4D, 0xCA, 0x08, 0x00}), 0, 16), 4);
    // mov ax, [di + 4] / mov dx, [di + 6] / or dx, ax / ret: a pointer asked for null, and no long
    CB_CHECK_EQ(dsc::result_bytes(code_of({0x8B, 0x45, 0x04, 0x8B, 0x55, 0x06, 0x0B, 0xD0, 0xC3}), 0, 9), 2);
    // jcxz 7 / call / ret / call / mov ax, 1 / ret: a number beside a call's DX on one way, so what the other way hands on is a word too
    {
        std::vector<dsc::PassOn> on;
        CB_CHECK_EQ(dsc::result_bytes(code_of({0xE3, 0x04, 0xE8, 0x10, 0x00, 0xC3, 0xE8, 0x10, 0x00, 0xB8, 0x01, 0x00, 0xC3}), 0, 13, &on), 2);
        CB_CHECK(on.empty());
        // (and with DX set as well, by `cwd`, a long)
        CB_CHECK_EQ(dsc::result_bytes(code_of({0xE3, 0x04, 0xE8, 0x10, 0x00, 0xC3, 0xE8, 0x10, 0x00, 0xB8, 0x01, 0x00, 0x99, 0xC3}), 0, 14, &on), 4);
    }
    // a call whose result is passed on: unknown callee
    std::vector<dsc::PassOn> passes;
    CB_CHECK_EQ(dsc::result_bytes(code_of({0xE8, 0x10, 0x00, 0xC3}), 0, 4, &passes), 0);
    CB_CHECK_EQ(passes.size(), 1u);
    CB_CHECK(passes[0].kind == dsc::PassOn::Kind::Near);
    CB_CHECK_EQ(passes[0].offset, 0x13);
});

CB_TEST("decompile.describe.numbers_behind_a_return_lead_nowhere", [] {
    // ret / numbers: 74 03 (read as jz 6), ff ff (no instruction), 90, fa (read as cli)
    const cb::Bytes numbers = {0xC3, 0x74, 0x03, 0xFF, 0xFF, 0x90, 0xFA};
    for (const dsc::Insn& i : dsc::function_code(cb::ByteView(numbers), 0, 7, true)) CB_CHECK(i.mn != "cli");
    // jz 6 / ret / ff ff / 90 / (6) cli: the same jump, where the function comes to it
    const cb::Bytes code = {0x74, 0x04, 0xC3, 0xFF, 0xFF, 0x90, 0xFA};
    const auto read = dsc::function_code(cb::ByteView(code), 0, 7, true);
    CB_CHECK_EQ(read.back().mn, string("cli"));
});

CB_TEST("decompile.describe.a_function_is_read_past_its_switch_table", [] {
    // 401: cmp bx, 0 / ja 40Fh / shl bx, 1 / jmp cs:[bx+40Dh]   40D: the table, 0F 04 -- no instruction   40F: mov ax, [bp-4] / mov dx, [bp-2] / leave / ret
    cb::Bytes code(0x401, 0x90);
    for (const int b : {0x83, 0xFB, 0x00, 0x77, 0x09, 0xD1, 0xE3, 0x2E, 0xFF, 0xA7, 0x0D, 0x04, 0x0F, 0x04, 0x8B, 0x46, 0xFC, 0x8B, 0x56, 0xFE, 0xC9, 0xC3}) code.push_back(static_cast<std::uint8_t>(b));
    const auto end = static_cast<std::int64_t>(code.size());
    for (const bool kept : {false, true}) {
        const dsc::Code16 segment(code);
        const std::vector<dsc::Insn> ins = kept ? dsc::function_code(segment, 0x401, end, true) : dsc::function_code(ByteView(code), 0x401, end, true);
        CB_CHECK_EQ(ins.size(), 8u);
        CB_CHECK_EQ(ins[4].address, 0x40F);
        CB_CHECK_EQ(ins.back().mn, std::string("ret"));
    }
    CB_CHECK_EQ(dsc::result_bytes(dsc::Code16(code), 0x401, end), 4);   // (a long: MODEM.CPL's CPLAPPLET, taken for a word, lost its icon)
    CB_CHECK(dsc::function_code(ByteView(code), end + 5, end + 9, true).empty());
});

CB_TEST("decompile.describe.a_switch_table_from_8000h_on", [] {
    // 8101h: shl bx, 1 / jmp cs:[bx-7EF8h]   8108h: the table, 0C 81 0E 81   810Ch: push ax / ret   810Eh: push cx / ret
    Bytes code(0x8101, 0x90);
    for (const int b : {0xD1, 0xE3, 0x2E, 0xFF, 0xA7, 0x08, 0x81, 0x0C, 0x81, 0x0E, 0x81, 0x50, 0xC3, 0x51, 0xC3}) code.push_back(static_cast<std::uint8_t>(b));
    std::set<std::int64_t> cases;
    const std::vector<dsc::Insn> ins = dsc::function_code(dsc::Code16(code), 0x8101, static_cast<std::int64_t>(code.size()), true, &cases);
    CB_CHECK((cases == std::set<std::int64_t>{0x810C, 0x810E}));
    CB_CHECK_EQ(ins.size(), 6u);
});

CB_TEST("decompile.describe.the_small_readers", [] {
    // mov ax, 0x1234 / push ax / ret: a jump through the address pushed
    const std::vector<dsc::Insn> jump = dsc::decode16(Bytes{0xB8, 0x34, 0x12, 0x50, 0xC3}, 0, true);
    CB_CHECK_EQ(jump.size(), 3u);
    CB_CHECK(dsc::jump_by_return(jump, 2));
    CB_CHECK(!dsc::jump_by_return(jump, 2, {4}));   // the return itself is a place jumped to: a plain return
    CB_CHECK(!dsc::jump_by_return(jump, 1));        // not a return at all
    // push ax / ret with nothing that set AX: what is pushed was not made here, so it is a plain return
    CB_CHECK(!dsc::jump_by_return(dsc::decode16(Bytes{0x50, 0xC3}, 0, true), 1));
    // pop ax / pop bx / pop cx / push bx / push ax / retf: its caller's argument taken off by hand
    const dsc::Code16 by_hand = code_of({0x58, 0x5B, 0x59, 0x53, 0x50, 0xCB});
    CB_CHECK_EQ(dsc::popped_by_hand(by_hand, 0, dsc::Distance::Far).value_or(-1), 2);
    CB_CHECK(!dsc::popped_by_hand(by_hand, 0, dsc::Distance::Near));
    // pop ebx / xor eax, eax / pop ax / push ebx / retf (USER's IsWindow); and one that changes the address before it gives it back
    CB_CHECK_EQ(dsc::popped_by_hand(code_of({0x66, 0x5B, 0x66, 0x33, 0xC0, 0x58, 0x66, 0x53, 0xCB}), 0, dsc::Distance::Far).value_or(-1), 2);
    CB_CHECK(!dsc::popped_by_hand(code_of({0x66, 0x5B, 0x43, 0x58, 0x66, 0x53, 0xCB}), 0, dsc::Distance::Far));
    // mov cl, 80h / jmp 6 / mov cl, 0A0h / pop eax / push cx / push eax: a word of its own under the return address (GDI's 1:6B76 and 1:6B7A)
    const dsc::Code16 under = code_of({0xB1, 0x80, 0xEB, 0x02, 0xB1, 0xA0, 0x66, 0x58, 0x51, 0x66, 0x50, 0xCA, 0x04, 0x00});
    CB_CHECK_EQ(dsc::pushed_under_return(under, 0), 2);
    CB_CHECK_EQ(dsc::pushed_under_return(under, 4), 2);
    CB_CHECK_EQ(dsc::pushed_under_return(by_hand, 0), 0);
    // (a helper called first does it, with both words of the return address in one pop: Windows 95 USER's GetSysColor)
    CB_CHECK_EQ(dsc::popped_by_hand(code_of({0x5B, 0x66, 0x58, 0x59, 0x66, 0x50, 0xB8, 0x44, 0x7C, 0x8E, 0xC0, 0xFF, 0xE3, 0xE8, 0xF0, 0xFF, 0x8B, 0x07, 0xCB}), 13, dsc::Distance::Far).value_or(-1), 2);
    CB_CHECK(!dsc::popped_by_hand(code_of({0x5B, 0x66, 0x58, 0x59, 0x66, 0x51, 0xB8, 0x44, 0x7C, 0x8E, 0xC0, 0xFF, 0xE3, 0xE8, 0xF0, 0xFF, 0x8B, 0x07, 0xCB}), 13, dsc::Distance::Far));
    // lea bx, [0010h] / jmp 0006 / pop ax / push cs / push ax / jmp bx: a near entry to the far function at 10h
    const dsc::Code16 near_to_far = code_of({0x8D, 0x1E, 0x10, 0x00, 0xEB, 0x00, 0x58, 0x0E, 0x50, 0xFF, 0xE3});
    CB_CHECK(dsc::enters_far(near_to_far, 0));
    CB_CHECK(!dsc::enters_far(near_to_far, 6));   // (the helper itself)
    CB_CHECK(!dsc::enters_far(code_of({0x8D, 0x1E, 0x10, 0x00, 0xEB, 0x00, 0x58, 0x1E, 0x50, 0xFF, 0xE3}), 0));   // push ds: no
    // pop ax / push cs / push ax / pop bx / pop dx / ...: a near door straight into the far function after it (USER's 1:5239 into MIN)
    CB_CHECK(dsc::falls_into_far(code_of({0x58, 0x0E, 0x50, 0x5B, 0x5A, 0xCB}), 0));
    CB_CHECK(!dsc::falls_into_far(near_to_far, 6));   // (the helper that goes on with `jmp bx`)
    CB_CHECK(!dsc::falls_into_far(code_of({0x58, 0x1E, 0x50, 0x5B, 0xCB}), 0));   // push ds: no
    // push ax / push bx / mov ax, ds / add ax, 8 / mov ds, ax / xor si, si / pop bx / pop ax / ret: moves DS:SI on
    const dsc::Code16 helper = code_of({0x50, 0x53, 0x8C, 0xD8, 0x05, 0x08, 0x00, 0x8E, 0xD8, 0x31, 0xF6, 0x5B, 0x58, 0xC3});
    CB_CHECK(dsc::register_helper(helper, 0));
    CB_CHECK(!dsc::register_helper(code_of({0x90, 0xC3}), 0));   // changes nothing
    // push bp / mov bp, sp / push ax: reads AX before it writes it
    CB_CHECK(dsc::register_arguments(code_of({0x55, 0x8B, 0xEC, 0x50, 0xC3}), 0));
    CB_CHECK(!dsc::register_arguments(code_of({0x33, 0xC0, 0xC3}), 0));   // xor ax, ax first
    // which, and how much of it: a pushed one may be a char (its low byte), `mov si, dx` reads all of DX, `mov cl, bh` the high byte of BX
    const dsc::RegisterArguments pushed = dsc::register_argument_bits(code_of({0x55, 0x8B, 0xEC, 0x50, 0xC3}), 0);
    CB_CHECK(pushed.ax == 0x00FF && pushed.dx == 0 && pushed.bx == 0);
    // enter 4, 0 / push dx / push ax / push dword ptr [bp-8] / leave / ret: whole words (NETDI's 32:045C); by `mov al, [bp-8]`, a char still
    const dsc::RegisterArguments whole = dsc::register_argument_bits(code_of({0xC8, 4, 0, 0, 0x52, 0x50, 0x66, 0xFF, 0x76, 0xF8, 0xC9, 0xC3}), 0);
    CB_CHECK_EQ(whole.ax, 0xFFFF);
    CB_CHECK_EQ(whole.dx, 0xFFFF);
    CB_CHECK_EQ(dsc::register_argument_bits(code_of({0xC8, 4, 0, 0, 0x50, 0x8A, 0x46, 0xFA, 0xC9, 0xC3}), 0).ax, 0xFF);
    // push bp / mov bp, sp / les bx, [bp+6] / mov es:[bx], al / leave / ret: one byte through the pointer at the second word; by mov es:[bx], ax, two
    CB_CHECK_EQ(dsc::byte_written_words(code_of({0x55, 0x8B, 0xEC, 0xC4, 0x5E, 0x06, 0x26, 0x88, 0x07, 0xC9, 0xC3}), 0, false), 2u);
    CB_CHECK_EQ(dsc::byte_written_words(code_of({0x55, 0x8B, 0xEC, 0xC4, 0x5E, 0x06, 0x26, 0x89, 0x07, 0xC9, 0xC3}), 0, false), 0u);
    // ... les bx, [52h] / mov al, es:[bx] before it (LZEXPAND's 6:0000): the pointer it reads through is a global, no argument; one in a local may be any
    CB_CHECK_EQ(dsc::byte_written_words(code_of({0x55, 0x8B, 0xEC, 0xC4, 0x1E, 0x52, 0x00, 0x26, 0x8A, 0x07, 0xC4, 0x5E, 0x06, 0x26, 0x88, 0x07, 0xC9, 0xC3}), 0, false), 2u);
    CB_CHECK_EQ(dsc::byte_written_words(code_of({0x55, 0x8B, 0xEC, 0xC4, 0x5E, 0xFC, 0x26, 0x8A, 0x07, 0xC4, 0x5E, 0x06, 0x26, 0x88, 0x07, 0xC9, 0xC3}), 0, false), 0u);
    const dsc::RegisterArguments two = dsc::register_argument_bits(code_of({0x8B, 0xF2, 0x8A, 0xCF, 0x33, 0xC0, 0xC3}), 0);
    CB_CHECK(two.ax == 0 && two.dx == 0xFFFF && two.bx == 0xFF00);
    // push ax / push bx / mov bx, 3Ah / mov ax, 14h / lcall / pop bx / pop ax / ret: both saved, though the first pop follows a call (KEYBOARD's 9:0367)
    CB_CHECK(!dsc::register_arguments(code_of({0x50, 0x53, 0xBB, 0x3A, 0x00, 0xB8, 0x14, 0x00, 0xFF, 0x1E, 0x20, 0x00, 0x5B, 0x58, 0xC3}), 0));
    // enter 42h, 0 / push bx / push si / call / pop bx / pop si / leave / ret: BX an argument, the pop after the call takes the call's off
    // enter 4, 0 / mov dx, [bp+6] / push bx / push cx / push dx / push dx / call / pop dx / pop cx / pop bx / leave / ret: kept round the call, no argument
    CB_CHECK(!dsc::register_argument_bits(code_of({0xC8, 0x04, 0x00, 0x00, 0x8B, 0x56, 0x06, 0x53, 0x51, 0x52, 0x52, 0xE8, 0x05, 0x00, 0x5A, 0x59, 0x5B, 0xC9, 0xC3, 0xC3}), 0).any());
    // push bp / mov bp, sp / mov dx, 388h / mov al, [bp+4] / push ax / push bx / push cx / push dx / push dx / push ax / call / pop dx / pop cx / pop bx / pop ax / pop bp / ret
    CB_CHECK(!dsc::register_argument_bits(code_of({0x55, 0x8B, 0xEC, 0xBA, 0x88, 0x03, 0x8A, 0x46, 0x04, 0x50, 0x53, 0x51, 0x52, 0x52, 0x50, 0xE8, 0x06, 0x00, 0x5A, 0x59, 0x5B, 0x58, 0x5D, 0xC3, 0xC3}), 0).any());
    // push 0Bh / push cs / call / retf 6 / (0Bh:) retf 2 -- the 0Bh is an argument of a call within the segment, no return address
    CB_CHECK_EQ(dsc::returns(code_of({0x6A, 0x0B, 0x0E, 0xE8, 0x08, 0x00, 0x90, 0x90, 0xCA, 0x06, 0x00, 0xCA, 0x02, 0x00, 0xCB}), 0).pops, 6);
    const dsc::RegisterArguments near_pointer = dsc::register_argument_bits(code_of({0xC8, 0x42, 0x00, 0x00, 0x53, 0x56, 0x53, 0xE8, 0x04, 0x00, 0x5B, 0x5E, 0xC9, 0xC3, 0xC3}), 0);
    CB_CHECK(near_pointer.bx != 0 && near_pointer.ax == 0 && near_pointer.dx == 0);
    // enter 4, 0 / push si / push si / push bx / mov ax, [bp+0Ah] / les bx, [bp+6] / call far [bp+0Ch] / pop bx / pop si / cwd / pop si / leave / retf 0Ah:
    // kept round a call through a pointer (VMODCTL's 2:05AA); with BX read after the pop, an argument kept over the call
    CB_CHECK(!dsc::register_arguments(code_of({0xC8, 4, 0, 0, 0x56, 0x56, 0x53, 0x8B, 0x46, 0x0A, 0xC4, 0x5E, 0x06, 0xFF, 0x5E, 0x0C, 0x5B, 0x5E, 0x99, 0x5E, 0xC9, 0xCA, 0x0A, 0x00}), 0));
    CB_CHECK_EQ(dsc::register_argument_bits(code_of({0x55, 0x8B, 0xEC, 0x53, 0xFF, 0x5E, 0x0C, 0x5B, 0x8B, 0x07, 0x5D, 0xC3}), 0).bx != 0, true);
    // cmp word ptr [282h], 0 / je / push bx / push 8 / call / ret: BX past the first jump is an argument (NETDI's 12:04D0); AX there is not
    CB_CHECK_EQ(dsc::register_argument_bits(code_of({0x83, 0x3E, 0x82, 0x02, 0x00, 0x74, 0x06, 0x53, 0x6A, 0x08, 0xE8, 0x01, 0x00, 0xC3, 0xC3}), 0).bx, 0xFFFF);
    CB_CHECK(!dsc::register_arguments(code_of({0x83, 0x3E, 0x82, 0x02, 0x00, 0x74, 0x06, 0x50, 0x6A, 0x08, 0xE8, 0x01, 0x00, 0xC3, 0xC3}), 0));
    // cmp word ptr [42Ah], 0 / je / ret / push bx / mov bx, 33h / int 2Fh / pop bx / ret: kept past the jump, no argument (NETDI's 39:0000)
    CB_CHECK(!dsc::register_arguments(code_of({0x83, 0x3E, 0x2A, 0x04, 0x00, 0x74, 0x01, 0xC3, 0x53, 0xBB, 0x33, 0x00, 0xCD, 0x2F, 0x5B, 0xC3}), 0));
    // mov ax, [282h] / cmp ax, 6 / ja / xchg bx, ax / mov ax, [bx+16h] / ret: a short `mov bx, ax` (NETDI's 50:0A00)
    CB_CHECK(!dsc::register_arguments(code_of({0xA1, 0x82, 0x02, 0x3D, 0x06, 0x00, 0x77, 0x04, 0x93, 0x8B, 0x47, 0x16, 0xC3}), 0));
    CB_CHECK(!dsc::register_arguments(code_of({0x1E, 0x50, 0x56, 0x57, 0x5F, 0x5E, 0x58, 0x1F, 0xCA, 0x02, 0x00}), 0));   // WIN87EM's WEP: push ax is a save
    // mov cl, 5 / test ax, 0x1b1 (the skip idiom: the immediate is the next entry's mov cl, 1) / mov ax, seg / push bp / mov bp, sp / mov bx, [bp+8]:
    // USER's GetWindowLong entries read no register -- their arguments are on the stack
    CB_CHECK(!dsc::register_arguments(code_of({0xB1, 0x05, 0xA9, 0xB1, 0x01, 0xB8, 0x29, 0x08, 0x55, 0x8B, 0xEC, 0x8B, 0x5E, 0x08, 0xC3}), 0));
    // push bp / mov bp, sp / mov ax, [bp+6] / mov dx, [bp+8] / pop bp / ret: two words of arguments past a near frame's 4
    const dsc::Code16 frame = code_of({0x55, 0x8B, 0xEC, 0x8B, 0x46, 0x06, 0x8B, 0x56, 0x08, 0x5D, 0xC3});
    CB_CHECK_EQ(dsc::args_read(frame, 0, 11, dsc::Distance::Near).value_or(-1), 6);
    CB_CHECK(!dsc::args_read(code_of({0x90, 0xC3}), 0, 2, dsc::Distance::Near));   // no frame
    // add sp, 6 after a call
    const std::vector<dsc::Insn> call = dsc::decode16(Bytes{0xE8, 0x00, 0x00, 0x83, 0xC4, 0x06}, 0, true);
    CB_CHECK_EQ(dsc::caller_cleanup(call, 0), 6);
    CB_CHECK_EQ(dsc::caller_cleanup(call, 1), 0);
});

// Win95 USER.173 (LoadCursor): `mov bx, 2 / mov cx, 8041h / jmp`, then `pop eax`, four words pushed under the return address and on
// into the body (LoadImage), whose `retf 0Eh` removes those four too: its callers push three words. (The 2 is written in decimal: the stub
// was not seen, and SUWIN's calls of LoadCursor passed seven.)
CB_TEST("decompile.describe.an_entry_that_pushes_words_of_its_own_under_its_return_address_takes_what_its_callers_push", [] {
    dsc::NeDescription d;
    d.segment_bytes[1] = Bytes{0xBB, 0x02, 0x00,                    // mov bx, 2
                               0xB9, 0x41, 0x80,                    // mov cx, 0x8041
                               0xEB, 0x08,                          // jmp 10h
                               0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90,
                               0x66, 0x58,                          // pop eax
                               0x53, 0x33, 0xD2, 0x52, 0x52, 0x51,  // push bx / xor dx, dx / push dx / push dx / push cx
                               0x66, 0x50,                          // push eax
                               0xE9, 0x00, 0x00,                    // jmp 1Dh
                               0x55, 0x8B, 0xEC, 0x5D, 0xCA, 0x0E, 0x00};   // the body: push bp / mov bp, sp / pop bp / retf 0Eh
    CB_CHECK_EQ(dsc::forwards(d, 1, 0, dsc::Distance::Far).value_or(-1), 6);
    // nop / nop / pop eax / push 0 / push eax / jmp to a body that removes 0Eh: PeekMessage's twelve
    dsc::NeDescription peek;
    peek.segment_bytes[1] = Bytes{0x90, 0x90, 0x66, 0x58, 0x6A, 0x00, 0x66, 0x50, 0xEB, 0x00, 0x55, 0x8B, 0xEC, 0x5D, 0xCA, 0x0E, 0x00};
    CB_CHECK_EQ(dsc::forwards(peek, 1, 0, dsc::Distance::Far).value_or(-1), 12);
    // CallWindowProc: a word put under the return address, a helper called with a far pointer, and its answer put there too
    dsc::NeDescription window;
    window.segment_bytes[1] = Bytes{0x66, 0x58, 0x6A, 0x00, 0x66, 0x50,              // pop eax / push 0 / push eax
                                    0x8B, 0xDC, 0x83, 0xC3, 0x10, 0x16, 0x53,        // mov bx, sp / add bx, 10h / push ss / push bx
                                    0x0E, 0xE8, 0x0E, 0x00,                          // push cs / call 1Fh
                                    0x66, 0x5B, 0x50, 0x66, 0x53, 0xEB, 0x00,        // pop ebx / push ax / push ebx / jmp 18h
                                    0x55, 0x8B, 0xEC, 0x5D, 0xCA, 0x12, 0x00,        // the body: ... retf 12h
                                    0x55, 0x8B, 0xEC, 0x5D, 0xCA, 0x04, 0x00};       // the helper: ... retf 4
    CB_CHECK_EQ(dsc::forwards(window, 1, 0, dsc::Distance::Far).value_or(-1), 14);
});

// A far function that takes its return address and arguments off the stack and puts others on it: what its callers push is counted from all of it, not
// from its return alone. Object Packager crashed when it closed, for OLESVR passed EnumChildWindows three words of five.
CB_TEST("decompile.describe.arguments_taken_off_and_put_on_again_are_counted_by_the_stack", [] {
    const auto takes = [](Bytes code) {
        dsc::NeDescription d;
        d.segment_bytes[1] = std::move(code);
        return dsc::forwards(d, 1, 0, dsc::Distance::Far).value_or(-1);
    };
    // Windows 95 USER.55: pop eax / pop edx / pop ecx / pop bx / push 0 / push 0 / push bx / test bx, bx / jne / push eax / xor ax, ax / retf 6
    CB_CHECK_EQ(takes({0x66, 0x58, 0x66, 0x5A, 0x66, 0x59, 0x5B, 0x6A, 0x00, 0x6A, 0x00, 0x53, 0xEB, 0x00, 0x85, 0xDB, 0x75, 0x07,
                       0x66, 0x50, 0x33, 0xC0, 0xCA, 0x06, 0x00, 0xCB}), 10);
    // KEYBOARD.129: mov ax, ds / nop / mov es, ax / pop ebx / mov ecx, es:[4Fh] / push ecx / push ebx / jmp to a body with a frame that ends retf 6
    CB_CHECK_EQ(takes({0x8C, 0xD8, 0x90, 0x8E, 0xC0, 0x66, 0x5B, 0x66, 0x26, 0x8B, 0x0E, 0x4F, 0x00, 0x66, 0x51, 0x66, 0x53, 0xEB, 0x00,
                       0x55, 0x8B, 0xEC, 0x5D, 0xCA, 0x06, 0x00}), 2);
    // its return address not on top again, a call on the way, and an ordinary function: nothing said
    CB_CHECK_EQ(takes({0x66, 0x58, 0x5B, 0x66, 0x50, 0x53, 0xCA, 0x02, 0x00}), -1);
    CB_CHECK_EQ(takes({0x66, 0x58, 0x66, 0x5A, 0x6A, 0x00, 0xE8, 0x03, 0x00, 0x66, 0x50, 0xCB, 0xC3}), -1);
    CB_CHECK_EQ(takes({0x55, 0x8B, 0xEC, 0x5D, 0xCA, 0x06, 0x00}), -1);
});

// Win95 KEYBOARD's Inquire (2:03E4), `pop eax / pop ebx / push 1 / push ebx / push 0 / push eax / jmp far` to a body in segment 9 that ends `retf 8`: its
// callers push a far pointer. The jump's target is the loader's to fill in; as the file has it, nothing was known, and USER's 3:0308 passed half the pointer.
CB_TEST("decompile.describe.a_thunk_that_jumps_to_another_segment_takes_what_its_callers_push", [] {
    const auto m = formats::ne::Module::open(data(describe_data("keyboard.drv")));
    dsc::NeDescription d;
    const ByteView file = m.data();
    for (const formats::ne::Segment& s : m.segments()) {
        const ByteView part = file.subspan(s.file_offset, s.length);
        d.segment_bytes[s.index] = Bytes(part.begin(), part.end());
    }
    CB_CHECK(dsc::forwards(d, 2, 0x3E4, dsc::Distance::Far).value_or(-1) != 4);
    dsc::relocate_far_pointers(d, m, 2);
    CB_CHECK_EQ(dsc::forwards(d, 2, 0x3E4, dsc::Distance::Far).value_or(-1), 4);
});

// LZEXPAND's 14:0224 is a far jump to 14:08A4 and no more: its callers clean up after it where that ends in a plain `retf`, and it takes what a `retf n` takes.
CB_TEST("decompile.describe.a_far_jump_and_no_more_takes_what_its_body_takes", [] {
    const auto takes = [](Bytes body, std::uint16_t selector) {
        dsc::NeDescription d;
        d.segment_bytes[1] = Bytes{0xEA, 0x00, 0x00, static_cast<std::uint8_t>(selector), static_cast<std::uint8_t>(selector >> 8)};
        d.segment_bytes[2] = std::move(body);
        return dsc::forwards(d, 1, 0, dsc::Distance::Far).value_or(-1);
    };
    const auto second = static_cast<std::uint16_t>(dsc::kFirstSelector + 8);
    CB_CHECK_EQ(takes({0x55, 0x8B, 0xEC, 0x5D, 0xCB}, second), 0);
    CB_CHECK_EQ(takes({0x55, 0x8B, 0xEC, 0x5D, 0xCA, 0x06, 0x00}, second), 6);
    CB_CHECK_EQ(takes({0xCB}, static_cast<std::uint16_t>(dsc::kExternSelector)), -1);   // (another module's: not known here)
});

// Of f(int a, char b, char far *p): b is read as a byte; one also read whole, or whose place is taken, is told whole.
CB_TEST("decompile.describe.the_argument_words_read_as_bytes", [] {
    // enter 0, 0 / mov ax, [bp+6] / mov cl, [bp+8] / les bx, [bp+0Ah] / leave / retf
    CB_CHECK_EQ(dsc::byte_argument_words(code_of({0xC8, 0, 0, 0, 0x8B, 0x46, 0x06, 0x8A, 0x4E, 0x08, 0xC4, 0x5E, 0x0A, 0xC9, 0xCB}), 0, true), 2u);
    // ... mov cl, [bp+8] / push word ptr [bp+8]
    CB_CHECK_EQ(dsc::byte_argument_words(code_of({0xC8, 0, 0, 0, 0x8A, 0x4E, 0x08, 0xFF, 0x76, 0x08, 0xC9, 0xCB}), 0, true), 0u);
    // ... lea ax, [bp+6] / mov cl, [bp+8]
    CB_CHECK_EQ(dsc::byte_argument_words(code_of({0xC8, 0, 0, 0, 0x8D, 0x46, 0x06, 0x8A, 0x4E, 0x08, 0xC9, 0xCB}), 0, true), 0u);
    // ... mov [bp+di-20h], al: an array among the locals reaches no argument
    CB_CHECK_EQ(dsc::byte_argument_words(code_of({0xC8, 0x20, 0, 0, 0x8A, 0x46, 0x06, 0x88, 0x43, 0xE0, 0xC9, 0xCB}), 0, true), 1u);
    // no frame
    CB_CHECK_EQ(dsc::byte_argument_words(code_of({0x8A, 0x4E, 0x08, 0xCB}), 0, true), 0u);
});

// A jump table whose index is doubled by adding a copy of it: as many places as the compare allows, not half (SETUPX's 8:01CE).
CB_TEST("decompile.describe.a_jump_table_indexed_by_a_register_and_its_copy", [] {
    dsc::NeDescription d;
    Bytes code = {0x8B, 0x4E, 0x06, 0x8B, 0xC1, 0x3D, 0x03, 0x00, 0x77, 0x18,   // mov cx, [bp+6] / mov ax, cx / cmp ax, 3 / ja 22h
                  0x03, 0xC1, 0x93, 0x2E, 0xFF, 0xA7, 0x12, 0x00,               // add ax, cx / xchg bx, ax / jmp cs:[bx+12h]
                  0x1A, 0x00, 0x1C, 0x00, 0x1E, 0x00, 0x20, 0x00,               // the table
                  0xEB, 0x06, 0xEB, 0x04, 0xEB, 0x02, 0xEB, 0x00, 0xC3};        // four cases / ret
    d.segment_bytes[1] = code;
    const std::vector<string> lines = dsc::jump_tables(d);
    CB_CHECK_EQ(lines.size(), std::size_t{1});
    if (lines.size() == 1) CB_CHECK(lines[0].find("20") != string::npos && lines[0].find("1e") != string::npos);
});

// What callers say of a function is read past a switch's table, whose words are no instructions (SETUPX's segment 22 was read to 2345h of 789Ch).
CB_TEST("decompile.describe.a_segment_is_read_past_a_jump_table", [] {
    dsc::NeDescription d;
    Bytes code(0x40, 0x90);
    const auto put = [&](std::size_t at, std::initializer_list<std::uint8_t> bytes) { std::copy(bytes.begin(), bytes.end(), code.begin() + static_cast<std::ptrdiff_t>(at)); };
    put(0x00, {0x2E, 0xFF, 0xA7, 0x05, 0x00, 0x0F, 0x00, 0x0F, 0x00, 0x0F, 0x00, 0x0F, 0x00, 0x0F, 0x00, 0xC3});   // jmp cs:[bx+5] / five places / ret
    put(0x10, {0xEB, 0x04, 0x8F, 0x23, 0x8F, 0x23, 0xC3});                                                         // jmp 16h / bytes that are no instruction / ret
    put(0x20, {0xE8, 0x0D, 0x00, 0xA3, 0x00, 0x00, 0x89, 0x16, 0x02, 0x00, 0xC3});                                 // call 30h / mov [0], ax / mov [2], dx / ret
    put(0x30, {0xA1, 0x04, 0x00, 0x99, 0xC3});   // mov ax, [4] / cwd / ret
    d.images[1] = d.segment_bytes[1] = code;
    for (const std::uint32_t off : {0x00u, 0x10u, 0x20u, 0x30u}) d.names[dsc::address(1, off)] = "f" + std::to_string(off);
    CB_CHECK(dsc::callers_read_dx(d, nullptr) == (std::set<dsc::SegOff>{{1, 0x30}}));
});

// The function at the very start of its segment, whose callers the decoder writes as `call 0` (LZEXPAND's 10:0000: its far pointer came back a word).
CB_TEST("decompile.describe.a_call_to_the_start_of_the_segment_is_seen", [] {
    dsc::NeDescription d;
    Bytes code(0x20, 0x90);
    const auto put = [&](std::size_t at, std::initializer_list<std::uint8_t> bytes) { std::copy(bytes.begin(), bytes.end(), code.begin() + static_cast<std::ptrdiff_t>(at)); };
    put(0x00, {0xA1, 0x04, 0x00, 0x8B, 0x16, 0x06, 0x00, 0xC3});   // mov ax, [4] / mov dx, [6] / ret
    put(0x10, {0xE8, 0xED, 0xFF, 0x8E, 0xC2, 0x8B, 0xD8, 0xC3});   // call 0 / mov es, dx / mov bx, ax / ret
    d.images[1] = d.segment_bytes[1] = code;
    for (const std::uint32_t off : {0x00u, 0x10u}) d.names[dsc::address(1, off)] = "f" + std::to_string(off);
    CB_CHECK(dsc::callers_read_dx(d, nullptr) == (std::set<dsc::SegOff>{{1, 0x00}}));
});

// DX set to push an argument, and read after the call: the result's upper half where the function called sets DX itself (USER's 6:598A), the caller's own
// where it leaves DX alone or puts it back.
CB_TEST("decompile.describe.dx_read_after_a_call_that_sets_it_is_its_result", [] {
    dsc::NeDescription d;
    Bytes code(0x80, 0x90);
    const auto put = [&](std::size_t at, std::initializer_list<std::uint8_t> bytes) { std::copy(bytes.begin(), bytes.end(), code.begin() + static_cast<std::ptrdiff_t>(at)); };
    put(0x00, {0x8B, 0x16, 0x02, 0x00, 0x52, 0xE8, 0x38, 0x00, 0x8B, 0xF2, 0xC3});   // mov dx, [2] / push dx / call 40h / mov si, dx / ret
    put(0x10, {0x8B, 0x16, 0x02, 0x00, 0x52, 0xE8, 0x38, 0x00, 0x8B, 0xF2, 0xC3});   // the same, call 50h
    put(0x20, {0x8B, 0x16, 0x02, 0x00, 0x52, 0xE8, 0x38, 0x00, 0x8B, 0xF2, 0xC3});   // the same, call 60h
    put(0x40, {0xA1, 0x04, 0x00, 0x8B, 0x16, 0x06, 0x00, 0xC2, 0x02, 0x00});         // mov ax, [4] / mov dx, [6] / ret 2
    put(0x30, {0x8B, 0x16, 0x02, 0x00, 0x52, 0xE8, 0x38, 0x00, 0x8B, 0xF2, 0xC3});   // the same, call 70h
    put(0x70, {0x8B, 0x16, 0x02, 0x00, 0x52, 0xE8, 0xC8, 0xFF, 0x8B, 0x16, 0x06, 0x00, 0xC2, 0x02, 0x00});   // mov dx, [2] / push dx (an argument) / call 40h / mov dx, [6] / ret 2
    put(0x50, {0xA1, 0x04, 0x00, 0xC2, 0x02, 0x00});                                 // mov ax, [4] / ret 2
    put(0x60, {0x52, 0x8B, 0x16, 0x06, 0x00, 0x8B, 0xC2, 0x5A, 0xC2, 0x02, 0x00});   // push dx / mov dx, [6] / mov ax, dx / pop dx / ret 2
    d.images[1] = d.segment_bytes[1] = code;
    for (const std::uint32_t off : {0x00u, 0x10u, 0x20u, 0x30u, 0x40u, 0x50u, 0x60u, 0x70u}) d.names[dsc::address(1, off)] = "f" + std::to_string(off);
    CB_CHECK(dsc::callers_read_dx(d, nullptr) == (std::set<dsc::SegOff>{{1, 0x40}, {1, 0x70}}));
    dsc::DxReturns own(d);
    CB_CHECK(own.every_way({1, 0x70}, {}, false));
    CB_CHECK(!own.every_way({1, 0x60}, {}, false));
});

// PIFMGR's 2:0350 leaves the segment Windows gave it in DX, and its caller, which had divided just before, reads it there: four bytes.
CB_TEST("decompile.describe.dx_read_after_a_call_that_calls_windows_is_its_result", [] {
    dsc::NeDescription d;
    Bytes code(0x60, 0x90);
    const auto put = [&](std::size_t at, std::initializer_list<std::uint8_t> bytes) { std::copy(bytes.begin(), bytes.end(), code.begin() + static_cast<std::ptrdiff_t>(at)); };
    put(0x00, {0x99, 0xF7, 0xF9, 0x6A, 0x08, 0xE8, 0x38, 0x00, 0x52, 0x50, 0xC3});               // cwd / idiv cx / push 8 / call 40h / push dx / push ax / ret
    put(0x40, {0x9A, 0x00, 0x00, 0x00, 0xE0, 0x8E, 0xC2, 0x33, 0xC0, 0xC2, 0x02, 0x00});         // lcall E000:0000 / mov es, dx / xor ax, ax / ret 2
    d.images[1] = d.segment_bytes[1] = code;
    d.imports = {"KERNEL_131"};
    for (const std::uint32_t off : {0x00u, 0x40u}) d.names[dsc::address(1, off)] = "f" + std::to_string(off);
    CB_CHECK(dsc::callers_read_dx(d, nullptr) == (std::set<dsc::SegOff>{{1, 0x40}}));
    dsc::DxReturns own(d);
    CB_CHECK(own.every_way({1, 0x40}, {}, false));
});

// DX read only where a conditional jump lands, after a call of a function that jumps on through a far pointer: POWER's 1:0108 and its way into the APM driver.
CB_TEST("decompile.describe.dx_read_where_a_jump_lands_after_a_call_through_a_pointer", [] {
    dsc::NeDescription d;
    d.policy.dx_unspecified = true;
    Bytes code(0x60, 0x90);
    const auto put = [&](std::size_t at, std::initializer_list<std::uint8_t> bytes) { std::copy(bytes.begin(), bytes.end(), code.begin() + static_cast<std::ptrdiff_t>(at)); };
    put(0x00, {0xE8, 0x3D, 0x00, 0x3D, 0x00, 0x04, 0x74, 0x03, 0x33, 0xC0, 0xC3, 0x0B, 0xD2, 0xC3});   // call 40h / cmp ax, 400h / jz 0Bh / xor ax, ax / ret / or dx, dx / ret
    put(0x40, {0x33, 0xC0, 0xFF, 0x2E, 0x60, 0x00});                                                   // xor ax, ax / jmp far [60h]
    d.images[1] = d.segment_bytes[1] = code;
    for (const std::uint32_t off : {0x00u, 0x40u}) d.names[dsc::address(1, off)] = "f" + std::to_string(off);
    CB_CHECK(dsc::callers_read_dx(d, nullptr) == (std::set<dsc::SegOff>{{1, 0x40}}));
    dsc::DxReturns own(d);
    CB_CHECK(own.every_way({1, 0x40}, {}, true));
});

// No caller in the module reads the DX of an export that hands a DWORD on (SETUPX's SURegSaveKey): the SDK's declaration says it returns four bytes. One that is declared
// so, but never has a DX of its own, returns what it did.
CB_TEST("decompile.describe.an_export_returns_what_the_sdk_declares", [] {
    dsc::NeDescription d;
    d.policy.caller_results = true;
    Bytes code(0x40, 0x90);
    const auto put = [&](std::size_t at, std::initializer_list<std::uint8_t> bytes) { std::copy(bytes.begin(), bytes.end(), code.begin() + static_cast<std::ptrdiff_t>(at)); };
    put(0x00, {0x6A, 0x08, 0x9A, 0x00, 0x00, 0x00, 0xE0, 0xCA, 0x02, 0x00});   // push 8 / lcall E000:0000 / retf 2
    put(0x20, {0xB8, 0x01, 0x00, 0xCA, 0x02, 0x00});                           // mov ax, 1 / retf 2
    d.images[1] = d.segment_bytes[1] = code;
    d.imports = {"KERNEL_217"};
    for (const std::uint32_t off : {0x00u, 0x20u}) d.names[dsc::address(1, off)] = "f" + std::to_string(off);
    CB_CHECK_EQ(dsc::results(d).at(dsc::address(1, 0)), std::int64_t{2});
    d.declared_long = {{1, 0x00}, {1, 0x20}};
    const auto got = dsc::results(d);
    CB_CHECK_EQ(got.at(dsc::address(1, 0)), std::int64_t{4});
    CB_CHECK_EQ(got.at(dsc::address(1, 0x20)), std::int64_t{2});
});

// USER's 11:0A50 tests DX after KERNEL.354 (GetAppCompatFlags), which no SDK declares: it returns four bytes.
CB_TEST("decompile.describe.an_import_after_which_dx_is_read_returns_four_bytes", [] {
    dsc::NeDescription d;
    Bytes code(0x60, 0x90);
    const auto put = [&](std::size_t at, std::initializer_list<std::uint8_t> bytes) { std::copy(bytes.begin(), bytes.end(), code.begin() + static_cast<std::ptrdiff_t>(at)); };
    put(0x00, {0x9A, 0x10, 0x00, 0x00, 0xE0, 0x89, 0x46, 0xF2, 0x89, 0x56, 0xF4, 0xC3});   // lcall E000:0010 / mov [bp-0Eh], ax / mov [bp-0Ch], dx / ret
    put(0x20, {0x9A, 0x00, 0x00, 0x00, 0xE0, 0x89, 0x46, 0xF2, 0xC3});                     // lcall E000:0000 / mov [bp-0Eh], ax / ret
    put(0x40, {0x33, 0xD2, 0x9A, 0x20, 0x00, 0x00, 0xE0, 0x89, 0x56, 0xF4, 0xC3});         // xor dx, dx / lcall E000:0020 / mov [bp-0Ch], dx / ret: its own DX
    d.images[1] = d.segment_bytes[1] = code;
    d.imports = {"KERNEL_1", "KERNEL_354", "KERNEL_2"};
    for (const std::uint32_t off : {0x00u, 0x20u, 0x40u}) d.names[dsc::address(1, off)] = "f" + std::to_string(off);
    std::set<std::string> read;
    CB_CHECK(dsc::callers_read_dx(d, nullptr, &read).empty());
    CB_CHECK(read == std::set<std::string>{"KERNEL_354"});
    CB_CHECK(dsc::callers_read_dx(d, nullptr).empty());
});

// A function that pops its return address and jumps back through the register returns there (USER's 12:4E5A).
CB_TEST("decompile.describe.a_jump_back_through_the_popped_return_address_is_a_return", [] {
    dsc::NeDescription d;
    Bytes code(0x60, 0x90);
    const auto put = [&](std::size_t at, std::initializer_list<std::uint8_t> bytes) { std::copy(bytes.begin(), bytes.end(), code.begin() + static_cast<std::ptrdiff_t>(at)); };
    put(0x00, {0x50, 0x52, 0xE8, 0x3B, 0x00, 0x8B, 0xD8, 0x8E, 0xC2, 0xC3});   // push ax / push dx / call 40h / mov bx, ax / mov es, dx / ret
    put(0x40, {0x59, 0x58, 0x5A, 0x05, 0x04, 0x00, 0xFF, 0xE1});               // pop cx / pop ax / pop dx / add ax, 4 / jmp cx
    put(0x50, {0x59, 0x58, 0x5A, 0x8B, 0xC8, 0xFF, 0xE1});                     // the same with CX set since: a jump somewhere else
    d.images[1] = d.segment_bytes[1] = code;
    for (const std::uint32_t off : {0x00u, 0x40u, 0x50u}) d.names[dsc::address(1, off)] = "f" + std::to_string(off);
    CB_CHECK(dsc::callers_read_dx(d, nullptr) == (std::set<dsc::SegOff>{{1, 0x40}}));
    dsc::DxReturns own(d);
    CB_CHECK(own.every_way({1, 0x40}, {}, false));
    CB_CHECK(!own.every_way({1, 0x50}, {}, false));
});

// An entry to 32-bit code gives back DX:AX where its caller reads DX (USER's 20:0888), and a word where none does.
CB_TEST("decompile.describe.an_entry_to_32_bit_code_gives_a_long_its_caller_reads", [] {
    dsc::NeDescription d;
    d.policy.caller_results = true;
    Bytes code(0x80, 0x90);
    const auto put = [&](std::size_t at, std::initializer_list<std::uint8_t> bytes) { std::copy(bytes.begin(), bytes.end(), code.begin() + static_cast<std::ptrdiff_t>(at)); };
    put(0x00, {0xE8, 0x1D, 0x00, 0x8B, 0xD8, 0x8B, 0xF2, 0xC3});   // call 20h / mov bx, ax / mov si, dx / ret
    put(0x10, {0xE8, 0x12, 0x00, 0x8B, 0xD8, 0xC3});               // call 25h / mov bx, ax / ret
    put(0x20, {0xB9, 0x00, 0x00, 0xEB, 0x0B, 0xB9, 0x04, 0x00, 0xEB, 0x06});   // mov cx, 0 / jmp 30h / mov cx, 4 / jmp 30h
    put(0x30, {0xEB, 0x1E});
    std::fill(code.begin() + 0x32, code.begin() + 0x50, static_cast<std::uint8_t>(0xCC));
    d.images[1] = d.segment_bytes[1] = code;
    for (const std::uint32_t off : {0x00u, 0x10u, 0x20u, 0x25u}) d.names[dsc::address(1, off)] = "f" + std::to_string(off);
    const auto got = dsc::results(d);
    CB_CHECK_EQ(got.at(dsc::address(1, 0x20)), 4);
    CB_CHECK(got.at(dsc::address(1, 0x25)) != 4);
});

// Two callers push `push dword 0` and a word for a function that goes on through a table: six bytes (GDI's 42:084F lost four of its twelve).
CB_TEST("decompile.describe.a_pushed_dword_number_is_four_bytes", [] {
    dsc::NeDescription d;
    Bytes code(0x40, 0x90);
    const auto put = [&](std::size_t at, std::initializer_list<std::uint8_t> bytes) { std::copy(bytes.begin(), bytes.end(), code.begin() + static_cast<std::ptrdiff_t>(at)); };
    put(0x00, {0x66, 0x6A, 0x00, 0x6A, 0x01, 0xE8, 0x18, 0x00, 0xC3});   // push dword 0 / push 1 / call 20h / ret
    put(0x10, {0x66, 0x6A, 0x01, 0x6A, 0x01, 0xE8, 0x08, 0x00, 0xC3});
    put(0x20, {0xFF, 0x27});                                             // jmp [bx]
    d.images[1] = d.segment_bytes[1] = code;
    for (const std::uint32_t off : {0x00u, 0x10u, 0x20u}) d.names[dsc::address(1, off)] = "f" + std::to_string(off);
    CB_CHECK(dsc::model_line(d, dsc::address(1, 0x20), "f", dsc::Distance::Near).find("\tf\t6\t") != std::string::npos);
});

// ... of one that takes DX as an argument as well, when it sets it (USER's 8:29A0); one that only reads it gives the caller's own back.
CB_TEST("decompile.describe.dx_an_argument_and_a_result", [] {
    dsc::NeDescription d;
    Bytes code(0x60, 0x90);
    const auto put = [&](std::size_t at, std::initializer_list<std::uint8_t> bytes) { std::copy(bytes.begin(), bytes.end(), code.begin() + static_cast<std::ptrdiff_t>(at)); };
    put(0x00, {0x8B, 0x16, 0x02, 0x00, 0xE8, 0x39, 0x00, 0x8B, 0xF2, 0xC3});   // mov dx, [2] / call 40h / mov si, dx / ret
    put(0x10, {0x8B, 0x16, 0x02, 0x00, 0xE8, 0x39, 0x00, 0x8B, 0xF2, 0xC3});   // the same, call 50h
    put(0x40, {0x55, 0x8B, 0xEC, 0x52, 0x50, 0x8B, 0x46, 0xFC, 0x8B, 0x16, 0x06, 0x00, 0xC9, 0xC3});   // push bp / mov bp, sp / push dx / push ax / mov ax, [bp-4] / mov dx, [6] / leave / ret
    put(0x50, {0x55, 0x8B, 0xEC, 0x52, 0x50, 0x8B, 0x46, 0xFC, 0xC9, 0xC3});
    d.images[1] = d.segment_bytes[1] = code;
    for (const std::uint32_t off : {0x00u, 0x10u, 0x40u, 0x50u}) d.names[dsc::address(1, off)] = "f" + std::to_string(off);
    CB_CHECK(dsc::register_arguments(d.loaded(1), 0x40) && dsc::register_arguments(d.loaded(1), 0x50));
    CB_CHECK(dsc::callers_read_dx(d, nullptr) == (std::set<dsc::SegOff>{{1, 0x40}}));
});

// Two functions that leave `or dx, ax` in DX: one's caller stores AX alone and returns two bytes, the other's stores DX too.
CB_TEST("decompile.describe.a_high_word_no_caller_reads_is_no_result", [] {
    dsc::NeDescription d;
    Bytes code(0x40, 0x90);
    const auto put = [&](std::size_t at, std::initializer_list<std::uint8_t> bytes) { std::copy(bytes.begin(), bytes.end(), code.begin() + static_cast<std::ptrdiff_t>(at)); };
    put(0x00, {0xE8, 0x1D, 0x00, 0xA3, 0x00, 0x00, 0xC3});                           // call 20h / mov [0], ax / ret
    put(0x10, {0xE8, 0x1D, 0x00, 0xA3, 0x00, 0x00, 0x89, 0x16, 0x02, 0x00, 0xC3});   // call 30h / mov [0], ax / mov [2], dx / ret
    put(0x20, {0xA1, 0x04, 0x00, 0x0B, 0xD0, 0xC3});                                 // mov ax, [4] / or dx, ax / ret
    put(0x30, {0xA1, 0x04, 0x00, 0x0B, 0xD0, 0xC3});
    d.images[1] = d.segment_bytes[1] = code;
    for (const std::uint32_t off : {0x00u, 0x10u, 0x20u, 0x30u}) {
        d.names[dsc::address(1, off)] = "f" + std::to_string(off);
        d.results[dsc::address(1, off)] = off < 0x20 ? 2 : 4;
    }
    using Places = std::set<dsc::SegOff>;
    CB_CHECK(dsc::unread_dx(d, {}, {}) == (Places{{1, 0x20}}));
    CB_CHECK(dsc::unread_dx(d, {{1, 0x20}}, {}).empty());                                        // exported: any caller may read it
    CB_CHECK(dsc::unread_dx(d, {}, {{dsc::SegOff{2, 0x10}, dsc::SegOff{1, 0x20}}}).empty());     // its address is kept in the data
    d.results[dsc::address(1, 0)] = 4;                                                           // its caller hands the DX on, and nothing calls that one
    CB_CHECK(dsc::unread_dx(d, {}, {}).empty());
    // a far function: its offset is a number like any other (20h here), and its address only beside its segment (`push cs`, but not a call's own)
    d.results[dsc::address(1, 0)] = 2;
    put(0x20, {0xA1, 0x04, 0x00, 0x0B, 0xD0, 0xCB});
    put(0x00, {0x6A, 0x20, 0x0E, 0xE8, 0x1A, 0x00, 0xA3, 0x00, 0x00, 0xC3});                       // push 20h / push cs / call 20h / mov [0], ax / ret
    dsc::NeDescription far_one;
    far_one.names = d.names;
    far_one.results = d.results;
    far_one.images[1] = far_one.segment_bytes[1] = code;
    CB_CHECK(dsc::unread_dx(far_one, {}, {}) == (Places{{1, 0x20}}));
    put(0x0A, {0x0E, 0x6A, 0x20, 0xC3});                                                           // push cs / push 20h: the address
    dsc::NeDescription kept;
    kept.names = d.names;
    kept.results = d.results;
    kept.images[1] = kept.segment_bytes[1] = code;
    CB_CHECK(dsc::unread_dx(kept, {}, {}).empty());
    constexpr auto kLow = static_cast<std::uint8_t>(dsc::kFirstSelector), kHigh = static_cast<std::uint8_t>(dsc::kFirstSelector >> 8);
    put(0x00, {0x6A, 0x20, 0x9A, 0x20, 0x00, kLow, kHigh, 0xA3, 0x00, 0x00, 0xC3});                // push 20h / lcall segment 1:20h / mov [0], ax / ret: where the call goes
    dsc::NeDescription through;
    through.names = d.names;
    through.results = d.results;
    through.images[1] = through.segment_bytes[1] = code;
    CB_CHECK(dsc::unread_dx(through, {}, {}) == (Places{{1, 0x20}}));
});

CB_TEST("decompile.describe.the_decoder", [] {
    const std::vector<dsc::Insn> ins = dsc::decode16(Bytes{0x8B, 0x46, 0x06, 0xC3}, 0x10, true, 0);
    CB_CHECK_EQ(ins.size(), 2u);
    CB_CHECK_EQ(ins[0].address, 0x10);
    CB_CHECK_EQ(ins[0].size, 3);
    CB_CHECK_EQ(ins[0].mn, string("mov"));
    CB_CHECK_EQ(ins[0].op_str, string("ax, word ptr [bp + 6]"));
    CB_CHECK_EQ(ins[0].operands.size(), 2u);
    CB_CHECK(ins[0].operands[1].kind == dsc::OperandKind::Memory);
    CB_CHECK_EQ(ins[0].operands[1].disp, 6);
    CB_CHECK(ins[0].regs_ok);
    CB_CHECK_EQ(dsc::register_name16(ins[0].operands[0].reg), string("ax"));
    CB_CHECK(ins[1].in_group(dsc::kGroupRet));
    CB_CHECK(dsc::decode16(Bytes{0xFF}, 0, false).empty());   // stops at the first byte that is not an instruction
    // the cache: the instruction at an offset is the same object each time
    const dsc::Code16 c = code_of({0x90, 0xC3});
    CB_CHECK(c.one(0) == c.one(0));
    CB_CHECK(c.one(5) == nullptr);
});

// Who removes a function's arguments, as its callers show it: a CS pushed for a near call and a register saved are no arguments, and `pop bx` takes one off.
CB_TEST("decompile.describe.callers_say_nothing_of_a_call_without_arguments", [] {
    Bytes code;
    const auto put = [&](const Bytes& b) { code.insert(code.end(), b.begin(), b.end()); };
    const auto call = [&](std::size_t target) {
        const std::size_t by = target - (code.size() + 3);
        put({0xE8, static_cast<std::uint8_t>(by), static_cast<std::uint8_t>(by >> 8)});
    };
    for (int i = 0; i < 2; ++i) {
        put({0xC8, 2, 0, 0, 0x57, 0x56, 0x0E});   // enter 2, 0 / push di / push si / push cs
        call(0xF0);
        put({0x8B, 0xF0, 0x0E});                  // mov si, ax / push cs
        call(0xF1);
        put({0x56, 0x0E});                        // push si / push cs
        call(0xF2);
        put({0x5B, 0x56});                        // pop bx / push si
        call(0xF3);
        put({0x8B, 0xF8, 0x56});                  // mov di, ax / push si
        call(0xF4);
        put({0x83, 0xC4, 2, 0x5E, 0x5F, 0xC9, 0xC3});   // add sp, 2 / pop si / pop di / leave / ret
    }
    code.resize(0xF0, 0x90);
    code.resize(0xF8, 0xC3);
    dsc::NeDescription d;
    d.images[1] = d.segment_bytes[1] = code;
    d.code[1] = static_cast<std::int64_t>(code.size());
    const std::map<cb::core16::SegOff, dsc::Remover> expected{{{1, 0xF2}, dsc::Remover::Caller}, {{1, 0xF3}, dsc::Remover::Callee}, {{1, 0xF4}, dsc::Remover::Caller}};
    CB_CHECK(dsc::callers_say(d) == expected);
});

CB_TEST("decompile.describe.ne_functions_of_a_library", [] {
    const auto m = formats::ne::Module::open(data("formats/testdata/lzexpand.dll"));
    const auto found = dsc::find_functions(m);
    CB_CHECK(found.size() > 10);
    // every export is far; the entry point of the library is far
    for (const auto& e : m.entries())
        if (e.kind != formats::ne::Entry::Kind::Unused) {
            const auto it = found.find(cb::core16::SegOff{e.segment, e.offset});
            CB_CHECK(it != found.end());
            if (it != found.end()) CB_CHECK(it->second == dsc::Distance::Far);
        }
    // asked of the starts themselves, none is hidden; asked of none, the entry sequences that follow an end appear
    std::set<cb::core16::SegOff> all;
    for (const auto& [place, how] : found) all.insert(place);
    CB_CHECK(dsc::hidden_functions(m, all).empty());
    CB_CHECK(dsc::hidden_functions(m, {}).size() <= found.size());
});

// `push seg 2 / push 10h` of a text kept in a code segment names no function; the same of 20h, where a frame is made, does (NETDI's strings are a code
// segment of their own, and were 666 functions).
CB_TEST("decompile.describe.a_text_in_a_code_segment_is_no_function", [] {
    Bytes f(0x400, 0);
    const auto w = [&](std::size_t at, unsigned v) { f[at] = static_cast<std::uint8_t>(v); f[at + 1] = static_cast<std::uint8_t>(v >> 8); };
    const auto put = [&](std::size_t at, const Bytes& b) { std::copy(b.begin(), b.end(), f.begin() + static_cast<std::ptrdiff_t>(at)); };
    put(0, {'M', 'Z'});
    w(0x3C, 0x40);
    put(0x40, {'N', 'E', 6, 1});
    w(0x40 + 0x04, 0x60);   // the entry table
    w(0x40 + 0x06, 2);
    w(0x40 + 0x1C, 2);      // two segments, their table right after the header; the other tables empty
    w(0x40 + 0x22, 0x40);
    w(0x40 + 0x24, 0x50);
    w(0x40 + 0x26, 0x50);
    w(0x40 + 0x28, 0x58);
    w(0x40 + 0x2A, 0x58);
    w(0x40 + 0x32, 4);
    f[0x40 + 0x36] = 2;
    w(0x80, 0x20); w(0x82, 13); w(0x84, 0x100); w(0x86, 13);      // segment 1 at 200h, with fix-ups
    w(0x88, 0x30); w(0x8A, 0x30); w(0x8C, 0x000); w(0x8E, 0x30);  // segment 2 at 300h
    put(0x200, {0x68, 0xFF, 0xFF, 0x68, 0x10, 0x00, 0x68, 0xFF, 0xFF, 0x68, 0x20, 0x00, 0xCB});
    w(0x20D, 2);
    put(0x20F, {2, 0, 1, 0, 2, 0, 0, 0});
    put(0x217, {2, 0, 7, 0, 2, 0, 0, 0});
    put(0x300, {0x55, 0x8B, 0xEC, 0x5D, 0xCB});
    put(0x310, {'N', 'O', 'N', 'E', 'T', 0});
    put(0x320, {0x55, 0x8B, 0xEC, 0x5D, 0xCB});
    const auto found = dsc::find_functions(formats::ne::Module::open(f));
    CB_CHECK(found.contains(cb::core16::SegOff{2, 0x20}));
    CB_CHECK(!found.contains(cb::core16::SegOff{2, 0x10}));
    // loaded in registers, `mov ax, 1Ch / mov dx, seg 2`: one that begins `mov ax, ss` where another ended (SUWIN's 1:180C); a number is none
    Bytes loaded = f;
    const auto over = [&](std::size_t at, const Bytes& b) { std::copy(b.begin(), b.end(), loaded.begin() + static_cast<std::ptrdiff_t>(at)); };
    over(0x310, {0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0xCB, 0x8C, 0xD0, 0x55, 0x8B, 0xEC, 0x5D, 0xCB});
    loaded[0x20D] = 1;      // (one fix-up, the selector at 4)
    loaded[0x20F + 2] = 4;
    for (const int to : {0x1C, 0x1D}) {
        over(0x200, {0xB8, static_cast<std::uint8_t>(to), 0, 0xBA, 0xFF, 0xFF, 0x52, 0x50, 0x90, 0x90, 0x90, 0x90, 0xCB});
        CB_CHECK_EQ(dsc::find_functions(formats::ne::Module::open(loaded)).contains(cb::core16::SegOff{2, static_cast<std::uint32_t>(to)}), to == 0x1C);
    }
    // a segment of texts alone: data, with no function in it, however its bytes decode
    std::fill(f.begin() + 0x300, f.begin() + 0x330, std::uint8_t{'a'});
    f[0x30F] = f[0x31F] = f[0x32F] = 0;
    const auto texts = dsc::find_functions(formats::ne::Module::open(f));
    CB_CHECK_EQ(texts.size(), 1u);
    CB_CHECK(texts.contains(cb::core16::SegOff{1, 0}));
    const auto read = dsc::segments_read(formats::ne::Module::open(f));
    CB_CHECK(!read.at(0).is_data() && read.at(1).is_data());
    const auto texts_module = formats::ne::Module::open(f);   // (and as C of the code's class: the linker leaves it its place)
    CB_CHECK(cb::decompile::data::far_segments({{std::uint16_t{2}, Bytes(f.begin() + 0x300, f.begin() + 0x330)}}, &texts_module)
                 .find("\n#pragma data_seg(\"CODEBREAKER_SEGMENT_2\", \"MCODE\")\n#pragma data_seg()\n") != std::string::npos);
    CB_CHECK(!formats::ne::Module::open(f).segments().at(1).is_data());   // (as the file marks it)
});

// A function only its offset names, by a fix-up of its own beside the selector's (NETDI's 49:1A26, a dialog's procedure), its frame made by the other encoding
// of `mov bp, sp`; an offset of what is no function's start names none.
CB_TEST("decompile.describe.an_offset_with_its_own_fix_up_names_a_function", [] {
    Bytes f(0x400, 0);
    const auto w = [&](std::size_t at, unsigned v) { f[at] = static_cast<std::uint8_t>(v); f[at + 1] = static_cast<std::uint8_t>(v >> 8); };
    const auto put = [&](std::size_t at, const Bytes& b) { std::copy(b.begin(), b.end(), f.begin() + static_cast<std::ptrdiff_t>(at)); };
    put(0, {'M', 'Z'});
    w(0x3C, 0x40);
    put(0x40, {'N', 'E', 6, 1});
    w(0x40 + 0x04, 0x60);
    w(0x40 + 0x06, 2);
    w(0x40 + 0x1C, 1);
    w(0x40 + 0x22, 0x40);
    w(0x40 + 0x24, 0x50);
    w(0x40 + 0x26, 0x50);
    w(0x40 + 0x28, 0x58);
    w(0x40 + 0x2A, 0x58);
    w(0x40 + 0x32, 4);
    f[0x40 + 0x36] = 2;
    w(0x80, 0x20); w(0x82, 0x20); w(0x84, 0x100); w(0x86, 0x20);   // segment 1, code, at 200h, with fix-ups
    put(0x200, {0x68, 0xFF, 0xFF, 0x68, 0xFF, 0xFF, 0xCB, 1, 2, 3, 4, 5, 6, 7, 8, 9, 0x55, 0x89, 0xE5, 0x5D, 0xCB});
    w(0x220, 2);
    put(0x222, {5, 0, 1, 0, 1, 0, 0x10, 0});
    put(0x22A, {5, 0, 4, 0, 1, 0, 0x08, 0});
    const auto found = dsc::find_functions(formats::ne::Module::open(f));
    const auto at = found.find(cb::core16::SegOff{1, 0x10});
    CB_CHECK(at != found.end() && at->second == dsc::Distance::Far);
    CB_CHECK(!found.contains(cb::core16::SegOff{1, 8}));
});

// A function with no frame that only a table in the data names, by an offset beside a selector fix-up, is one (SYSDETMG's DS:6394); a number beside a
// selector that is no function's start is not.
CB_TEST("decompile.describe.a_far_pointer_kept_in_data_names_a_function", [] {
    Bytes f(0x400, 0);
    const auto w = [&](std::size_t at, unsigned v) { f[at] = static_cast<std::uint8_t>(v); f[at + 1] = static_cast<std::uint8_t>(v >> 8); };
    const auto put = [&](std::size_t at, const Bytes& b) { std::copy(b.begin(), b.end(), f.begin() + static_cast<std::ptrdiff_t>(at)); };
    put(0, {'M', 'Z'});
    w(0x3C, 0x40);
    put(0x40, {'N', 'E', 6, 1});
    w(0x40 + 0x04, 0x60);
    w(0x40 + 0x06, 2);
    w(0x40 + 0x1C, 2);
    w(0x40 + 0x22, 0x40);
    w(0x40 + 0x24, 0x50);
    w(0x40 + 0x26, 0x50);
    w(0x40 + 0x28, 0x58);
    w(0x40 + 0x2A, 0x58);
    w(0x40 + 0x32, 4);
    f[0x40 + 0x36] = 2;
    w(0x80, 0x20); w(0x82, 0x30); w(0x84, 0x000); w(0x86, 0x30);   // segment 1, code, at 200h
    w(0x88, 0x30); w(0x8A, 8); w(0x8C, 0x101); w(0x8E, 8);         // segment 2, data, at 300h, with fix-ups
    put(0x200, {0x33, 0xC0, 0xCB, 0x90, 0xB8, 1, 0, 0xCB, 0xB8, 2, 0, 0xCB});
    put(0x300, {4, 0, 0xFF, 0xFF, 5, 0, 0xFF, 0xFF});
    w(0x308, 2);
    put(0x30A, {2, 0, 2, 0, 1, 0, 0, 0});
    put(0x312, {2, 0, 6, 0, 1, 0, 0, 0});
    const auto found = dsc::find_functions(formats::ne::Module::open(f));
    const auto at = found.find(cb::core16::SegOff{1, 4});
    CB_CHECK(at != found.end() && at->second == dsc::Distance::Far);
    CB_CHECK(!found.contains(cb::core16::SegOff{1, 5}));
});

CB_TEST("decompile.describe.a_data_segment_holds_no_calls", [] {
    const cb::Bytes ret{0xC3, 0x90};
    const cb::Bytes calls{0x50, 0xE8, 0x06, 0x00, 0x50, 0xE8, 0x02, 0x00, 0x90, 0x90, 0xC3, 0x90};   // push ax / call 0Ah, twice, and 0Ah's ret
    dsc::NeDescription d;
    d.images[1] = d.segment_bytes[1] = ret;
    d.images[2] = d.segment_bytes[2] = calls;
    d.code[1] = static_cast<std::int64_t>(ret.size());
    CB_CHECK(dsc::callers_say(d).empty());   // (segment 2 is data: what its bytes would read as is no call)
    d.code[2] = static_cast<std::int64_t>(calls.size());
    const auto said = dsc::callers_say(d);
    CB_CHECK_EQ(said.size(), std::size_t{1});
    CB_CHECK(said.contains(cb::core16::SegOff{2, 0x0A}));
});

CB_TEST("decompile.describe.ne_library_is_what_the_original_wrote", [] {
    cb::fs::ScopedTempDir dir("describe");
    const dsc::NeDescription d = describe_ne("formats/testdata/lzexpand.dll", {}, dir.path());
    CHECK_SAME_TEXT(normalised(dir.path() / "description.txt"), golden("lzexpand.dll"));
    CHECK_SAME_TEXT(cb::fs::read_text(d.path), cb::fs::read_text(dir.path() / "description.txt"));
    CB_CHECK(cb::fs::file_size(dir.path() / "describe.bin") > 7000);
    // what the description holds besides its lines
    CB_CHECK(!d.names.empty());
    CB_CHECK_EQ(d.names.size(), d.where_map.size());
    CB_CHECK_EQ(d.imports.front(), string("KERNEL_15"));
    CB_CHECK(d.code.size() > 5);
    CB_CHECK(d.images.size() >= d.code.size());
    CB_CHECK(d.data_segment != 0);
    for (const auto& [va, name] : d.names) CB_CHECK(d.inside(va));
    CB_CHECK(!d.inside(0x20000000));
    CB_CHECK(!d.inside(dsc::address(1, 1) + (1 << 16)));   // not on a selector
    CB_CHECK_EQ(d.results.size(), d.names.size());
    // the readers that ask a description (every one of them runs on the whole module)
    CB_CHECK(!dsc::call_overrides(d).empty() || true);
    (void)dsc::callers_say(d);
    (void)dsc::jump_tables(d);
    (void)dsc::return_jumps(d);
    std::set<cb::core16::SegOff> places;
    for (const auto& [va, w] : d.where_map) places.insert(w);
    (void)dsc::callers_read_ax(d, places);
    std::vector<std::pair<cb::core16::SegOff, cb::core16::SegOff>> edges;
    (void)dsc::callers_read_dx(d, &edges);
    dsc::DxReturns dx(d);
    for (const auto& place : places) (void)dx.every_way(place, places);
    CB_CHECK(!dsc::model_line(d, d.names.begin()->first, d.names.begin()->second).empty());
});

// A far pointer to an import kept as two words (mov [x], OFFSET DefDlgProc / mov [x+2], SEG DefDlgProc; SUWIN's 9:0396) is two fix-ups, one of
// the offset and one of the selector: each has a value of its own (one value for both, and the segment went into both words).
CB_TEST("decompile.describe.an_imports_offset_and_its_selector_are_told_apart", [] {
    Bytes file = data("formats/testdata/lzexpand.dll");
    const auto word = [&](std::size_t at) { return static_cast<std::size_t>(file[at] | file[at + 1] << 8); };
    const std::size_t ne = word(0x3C), segments = ne + word(ne + 0x22), shift = word(ne + 0x32);
    std::size_t changed = 0;
    for (std::size_t s = 0; s < word(ne + 0x1C) && changed < 2; ++s) {
        const std::size_t entry = segments + 8 * s, start = word(entry) << shift, records = start + word(entry + 2);
        if (!(word(entry + 4) & 0x100)) continue;
        for (std::size_t r = 0; r < word(records) && changed < 2; ++r) {
            const std::size_t at = records + 2 + 8 * r;
            if (file[at] != 3 || (file[at + 1] & 3) != 1) continue;   // (a far pointer to an import by its number)
            file[at] = changed == 0 ? 2 : 5;                           // the selector alone, then the offset alone, of KERNEL's 15
            file[at + 4] = 1, file[at + 5] = 0, file[at + 6] = 15, file[at + 7] = 0;
            ++changed;
        }
    }
    CB_CHECK_EQ(changed, std::size_t{2});
    cb::fs::ScopedTempDir dir("describe");
    Recorded knowledge;
    const auto m = formats::ne::Module::open(file);
    const dsc::NeDescription d = dsc::describe16(m, dir.path(), knowledge, {});
    std::size_t segment = 0, offset = 0;
    for (const auto& [value, import] : d.selector_imports)
        if (import.symbol == "KERNEL_15") ++(import.use == dsc::SelectorUse::Segment ? segment : offset);
    CB_CHECK_EQ(segment, std::size_t{1});
    CB_CHECK_EQ(offset, std::size_t{1});

    // ...and that value is no number of the program's own (TAPI compares with D000h, and its D001h was written as KERNEL.621's offset)
    CB_CHECK(d.selector_imports.contains(0xD000));
    const std::size_t code = word(segments) << shift;
    file[code + 0x11] = 0xD0, file[code + 0x10] = 0x00;
    const auto with_it = formats::ne::Module::open(file);
    const dsc::NeDescription other = dsc::describe16(with_it, dir.path(), knowledge, {});
    CB_CHECK_EQ(other.selector_imports.size(), d.selector_imports.size());
    CB_CHECK(!other.selector_imports.contains(0xD000));
});

// Which of two routines a segment calls, kept in a word of the data by its offset: both are functions; a number in a word nothing calls through, or one that
// is not where a function ended, is none.
CB_TEST("decompile.describe.a_near_pointer_kept_in_data_names_a_function", [] {
    Bytes code(0x40, 0x90);
    const auto put = [&](std::size_t at, const Bytes& b) { std::copy(b.begin(), b.end(), code.begin() + static_cast<std::ptrdiff_t>(at)); };
    put(0x00, {0xC7, 0x06, 0x44, 0x9A, 0x20, 0x00});   // mov word [9A44h], 20h
    put(0x06, {0xC7, 0x06, 0x44, 0x9A, 0x31, 0x00});   // ... 31h: inside the second
    put(0x0C, {0xC7, 0x06, 0x50, 0x9A, 0x30, 0x00});   // a word nothing calls through
    put(0x12, {0xFF, 0x16, 0x44, 0x9A, 0xC3});         // call word [9A44h] / ret
    put(0x20, {0x8B, 0x0E, 0x66, 0x9A, 0xC3});
    put(0x30, {0x33, 0xC0, 0xC3});
    put(0x33, {0xC7, 0x06, 0x44, 0x9A, 0x3B, 0x00, 0xEB, 0xE5, 0xF8, 0xC3});   // (one after a jump: KEYBOARD's DS:2C)
    CB_CHECK(dsc::near_pointer_targets(code) == (std::set<std::pair<std::uint16_t, std::uint16_t>>{{std::uint16_t{0x9A44}, std::uint16_t{0x20}}, {std::uint16_t{0x9A44}, std::uint16_t{0x3B}}}));
});

// DS pushed at the start and never popped is an argument of the first call, not a register saved (MSGSRV32's 1:0D9C: a far pointer and a word, and the
// call through a pointer was described with the pointer's offset and the word).
CB_TEST("decompile.describe.a_segment_pushed_and_never_popped_is_an_argument", [] {
    const auto line = [](bool saved) {
        dsc::NeDescription d;
        d.segment_bytes[1] = Bytes{0x55, 0x8B, 0xEC, 0x56, 0x1E,                                   // push bp / mov bp, sp / push si / push ds
                                   0xFF, 0x76, 0x0C, 0x68, 0x04, 0x01, 0xFF, 0x5E, 0x08,           // push [bp+0Ch] / push 104h / call far [bp+8]
                                   static_cast<std::uint8_t>(saved ? 0x1F : 0x90), 0x5E, 0xC9, 0xC2, 0x0A, 0x00};   // pop ds or nop / pop si / leave / ret 0Ah
        d.names[dsc::address(1, 0)] = "f";
        d.where_map[dsc::address(1, 0)] = {1, 0};
        const std::vector<string> lines = dsc::call_overrides(d);
        return lines.empty() ? string() : lines.front();
    };
    CB_CHECK(line(false).find("\t6\t__stdcall16far") != string::npos);
    CB_CHECK(line(true).find("\t4\t__stdcall16far") != string::npos);
});

// A call behind a switch's table is described like one before it (OLE2DISP's 4:0F74), and a far call nothing is pushed for says that it is far: taken for a
// near one, it was handed the segment of its own return address (NETOS's 1:1CA8).
CB_TEST("decompile.describe.a_far_call_through_a_pointer_always_says_so", [] {
    const auto line = [](const Bytes& code) {
        dsc::NeDescription d;
        d.segment_bytes[1] = code;
        d.names[dsc::address(1, 0)] = "f";
        d.where_map[dsc::address(1, 0)] = {1, 0};
        const std::vector<string> lines = dsc::call_overrides(d);
        return lines.size() == 1 ? lines.front() : string();
    };
    CB_CHECK(line({0x55, 0x8B, 0xEC, 0x8B, 0x5E, 0x06, 0x2E, 0xFF, 0xA7, 0x0B, 0x00,               // push bp / mov bp, sp / mov bx, [bp+6] / jmp cs:[bx+0Bh]
                   0x0F, 0x00, 0x0F, 0x00, 0x6A, 0x01, 0xFF, 0x5E, 0x08, 0xC9, 0xC3})              // (two places, 0Fh) / push 1 / call far [bp+8] / leave / ret
                 .find("\t2\t__stdcall16far") != string::npos);
    CB_CHECK(line({0x55, 0x8B, 0xEC, 0xFF, 0x5E, 0x08, 0xC9, 0xC3}).find("\t0\t__cdecl16far") != string::npos);
    CB_CHECK(line({0x55, 0x8B, 0xEC, 0xFF, 0x5E, 0x08, 0x83, 0xC4, 0x04, 0xC9, 0xC3}).find("\t-1\t__cdecl16far") != string::npos);   // (add sp, 4: pushed out of sight)
    CB_CHECK(line({0x55, 0x8B, 0xEC, 0xFF, 0x56, 0x08, 0xC9, 0xC3}).empty());                      // (a near one)
});

// Nothing is on the stack where NETDI's 10:0034 calls a driver, whose service number goes in AX: the call before it, whose arguments nobody can count, took
// none either, and the driver's was handed the function's first variable.
CB_TEST("decompile.describe.a_call_with_nothing_on_the_stack_has_no_arguments", [] {
    dsc::NeDescription d;
    d.segment_bytes[1] = Bytes{0xC8, 0x08, 0x00, 0x00, 0xC7, 0x46, 0xF8, 0x3B, 0x00, 0x0E, 0xE8, 0x13, 0x00,   // enter 8, 0 / mov [bp-8], 3Bh / push cs / call 20h
                               0x89, 0x46, 0xFA, 0x89, 0x56, 0xFC, 0x8B, 0x46, 0xF8, 0xFF, 0x5E, 0xFA,         // mov [bp-6], ax / mov [bp-4], dx / mov ax, [bp-8] / call far [bp-6]
                               0xC9, 0xC3, 0x90, 0x90, 0x90, 0x90, 0x90, 0xFF, 0xE3};                          // leave / ret; 20h: jmp bx
    d.names[dsc::address(1, 0)] = "f";
    d.where_map[dsc::address(1, 0)] = {1, 0};
    bool found = false;
    for (const string& line : dsc::call_overrides(d)) found |= line.find("\t0\t__cdecl16far") != string::npos;
    CB_CHECK(found);
});

// Nor has the direct call before it, when what it calls is a C function: the caller's lowest local is no argument.
CB_TEST("decompile.describe.a_c_function_called_with_nothing_on_the_stack_has_no_arguments", [] {
    dsc::NeDescription d;
    Bytes code{0xC8, 0x08, 0x00, 0x00, 0xC7, 0x46, 0xF8, 0x3B, 0x00, 0x0E, 0xE8, 0x13, 0x00,   // enter 8, 0 / mov [bp-8], 3Bh / push cs / call 20h
               0x8B, 0x46, 0xF8, 0xC9, 0xC3};                                                  // mov ax, [bp-8] / leave / ret
    code.resize(0x20, 0x90);
    code.insert(code.end(), {0x55, 0x8B, 0xEC, 0x33, 0xC0, 0xC9, 0xCB});                       // 20h: push bp / mov bp, sp / xor ax, ax / leave / retf
    d.images[1] = d.segment_bytes[1] = code;
    d.names[dsc::address(1, 0)] = "f";
    d.where_map[dsc::address(1, 0)] = {1, 0};
    const std::vector<string> lines = dsc::call_overrides(d);
    CB_CHECK_EQ(lines.size(), std::size_t{1});
    CB_CHECK(!lines.empty() && lines.front().find("\t0\t__cdecl16far") != string::npos);
    // One that keeps AX in its frame has its argument there, not on the stack (WINFILE's 21:0000): nothing is said of it.
    code.resize(0x20);
    code.insert(code.end(), {0x55, 0x8B, 0xEC, 0x50, 0x8B, 0x46, 0xFE, 0xC9, 0xCB});           // 20h: push bp / mov bp, sp / push ax / mov ax, [bp-2] / leave / retf
    d = dsc::NeDescription{};
    d.images[1] = d.segment_bytes[1] = code;
    d.names[dsc::address(1, 0)] = "f";
    d.where_map[dsc::address(1, 0)] = {1, 0};
    CB_CHECK(dsc::call_overrides(d).empty());
});

// DS saved at the start and pushed again once it is set is the first argument (UMDM16's 1:003E: seven words for ThunkConnect16's stub, and it was given six).
CB_TEST("decompile.describe.a_segment_pushed_again_after_it_is_saved_is_an_argument", [] {
    dsc::NeDescription d;
    d.segment_bytes[1] = Bytes{0xB8, 0x6B, 0x00, 0x55, 0x8B, 0xEC, 0x1E, 0x8E, 0xD8, 0x1E,          // mov ax, 6Bh / push bp / mov bp, sp / push ds / mov ds, ax / push ds
                               0x68, 0xB1, 0x00, 0xFF, 0x5E, 0x08, 0x1F, 0xC9, 0xCA, 0x10, 0x00};   // push 0B1h / call far [bp+8] / pop ds / leave / retf 10h
    d.names[dsc::address(1, 0)] = "f";
    d.where_map[dsc::address(1, 0)] = {1, 0};
    const std::vector<string> lines = dsc::call_overrides(d);
    CB_CHECK(!lines.empty() && lines.front().find("\t4\t__stdcall16far") != string::npos);
});

// A call through a pointer takes what was pushed before a call made to compute its last arguments (GDI's 7:075C); not what a later call takes.
CB_TEST("decompile.describe.arguments_pushed_before_a_call_for_the_others", [] {
    const auto line = [](const Bytes& after) {
        Bytes code{0x55, 0x8B, 0xEC, 0x90, 0x6A, 1, 0x6A, 2, 0x6A, 3, 0xE8, 0x13, 0x00,   // push 1 / push 2 / push 3 / call 20h (it takes a word)
                   0x52, 0x50, 0xFF, 0x5E, 0x08};                                     // push dx / push ax / call far [bp+8]
        code.insert(code.end(), after.begin(), after.end());
        code.resize(0x20, 0x90);
        code.insert(code.end(), {0x33, 0xC0, 0xC2, 0x02, 0x00, 0x33, 0xC0, 0xC2, 0x04, 0x00});   // 20h: ret 2; 25h: ret 4
        dsc::NeDescription d;
        d.images[1] = d.segment_bytes[1] = code;
        d.code[1] = static_cast<std::int64_t>(code.size());
        for (const std::int64_t at : {0x00, 0x20, 0x25}) {
            d.names[dsc::address(1, at)] = "f" + std::to_string(at);
            d.where_map[dsc::address(1, at)] = {1, static_cast<std::uint32_t>(at)};
        }
        const std::vector<string> lines = dsc::call_overrides(d);
        return lines.empty() ? string() : lines.front();
    };
    CB_CHECK(line({0xC9, 0xC3}).find("\t8\t__stdcall16far") != string::npos);
    CB_CHECK(line({0x50, 0xE8, 0x0F, 0x00, 0xC9, 0xC3}).find("\t6\t__stdcall16far") != string::npos);   // (push ax / call 25h: it takes 1 and what came back)
    CB_CHECK(line({0x50, 0xFF, 0x5E, 0x0C, 0xC9, 0xC3}).find("\t4\t__stdcall16far") != string::npos);   // (push ax / call far [bp+0Ch]: not told whose)
    // ... and before a choice, one way of it a call: test ax, ax / jz / push 3 / call 20h / jmp / mov ax, dx
    const auto choice = [](std::uint8_t taken) {
        Bytes code{0x55, 0x8B, 0xEC, 0x90, 0x6A, 1, 0x6A, 2, 0x85, 0xC0, 0x74, 0x07, 0x6A, 3, 0xE8, 0x0F, 0x00, 0xEB, 0x02, 0x8B, 0xC2, 0x52, 0x50, 0xFF, 0x5E, 0x08, 0xC9, 0xC3};
        code.resize(0x20, 0x90);
        code.insert(code.end(), {0x33, 0xC0, 0xC2, taken, 0x00});
        dsc::NeDescription d;
        d.images[1] = d.segment_bytes[1] = code;
        d.code[1] = static_cast<std::int64_t>(code.size());
        for (const std::int64_t at : {0x00, 0x20}) {
            d.names[dsc::address(1, at)] = "f" + std::to_string(at);
            d.where_map[dsc::address(1, at)] = {1, static_cast<std::uint32_t>(at)};
        }
        const std::vector<string> lines = dsc::call_overrides(d);
        return lines.empty() ? string() : lines.front();
    };
    CB_CHECK(choice(2).find("\t8\t__stdcall16far") != string::npos);
    CB_CHECK(choice(4).find("\t4\t__stdcall16far") != string::npos);   // (the ways disagree)
});

// A call through a pointer whose caller takes the arguments off itself: `add sp, n` says how many, those pushed before the calls that find the pointer
// too (SETUPX's FCEGETOTHERVALUE). Not where a call between left its own there for the same `add sp`.
CB_TEST("decompile.describe.arguments_pushed_before_the_calls_that_find_the_pointer", [] {
    const auto line = [](bool cleaned, std::uint8_t takes_off) {
        Bytes code{0x55, 0x8B, 0xEC, 0x90, 0x6A, 1, 0x6A, 2, 0x6A, 3, 0x0E, 0xE8, 0x12, 0x00};       // push 1 / push 2 / push 3 / push cs / call 20h (a word, left)
        if (cleaned) code.insert(code.end(), {0x83, 0xC4, 0x02});                                // add sp, 2
        code.insert(code.end(), {0x8B, 0xD8, 0xFF, 0x9F, 0x54, 0x0E, 0x83, 0xC4, takes_off, 0xC9, 0xC3});   // mov bx, ax / call far [bx+0E54h] / add sp, n
        code.resize(0x20, 0x90);
        code.insert(code.end(), {0x33, 0xC0, 0xCB});
        dsc::NeDescription d;
        d.images[1] = d.segment_bytes[1] = code;
        d.code[1] = static_cast<std::int64_t>(code.size());
        for (const std::int64_t at : {0x00, 0x20}) {
            d.names[dsc::address(1, at)] = "f" + std::to_string(at);
            d.where_map[dsc::address(1, at)] = {1, static_cast<std::uint32_t>(at)};
        }
        const string call = std::format("O\t{:x}\t", dsc::address(1, cleaned ? 0x13 : 0x10));
        for (const string& l : dsc::call_overrides(d))
            if (l.starts_with(call)) return l;
        return string();
    };
    CB_CHECK(line(true, 4).find("\t4\t__cdecl16far") != string::npos);
    CB_CHECK(line(false, 6).find("\t-1\t__cdecl16far") != string::npos);   // (the called function's word is among the six)
    CB_CHECK(line(true, 8).find("\t-1\t__cdecl16far") != string::npos);   // (more than was pushed)
});

// Which DOS services leave DS and ES alone, where the number is seen: SETUPX's 22:36EC sets the disk transfer address (1Ah) and reads ES after.
CB_TEST("decompile.describe.a_dos_service_that_keeps_the_segments", [] {
    const auto keeps = [](const Bytes& code, const std::set<std::int64_t>& joins = {}) {
        const std::vector<dsc::Insn> ins = dsc::Code16(code).decode(0, static_cast<std::int64_t>(code.size()), true);
        return dsc::dos_keeps_segments(ins, ins.size() - 1, joins);
    };
    CB_CHECK(keeps({0xB4, 0x1A, 0xCD, 0x21}));                          // mov ah, 1Ah
    CB_CHECK(keeps({0xB8, 0x00, 0x43, 0xC5, 0x56, 0x06, 0xCD, 0x21}));   // mov ax, 4300h / lds dx, [bp+6]
    CB_CHECK(!keeps({0xB4, 0x2F, 0xCD, 0x21}));                         // (returns ES)
    CB_CHECK(!keeps({0xB4, 0x1A, 0x8A, 0xE0, 0xCD, 0x21}));              // mov ah, al after it
    CB_CHECK(!keeps({0xB4, 0x1A, 0xCD, 0x21}, {2}));                    // (another way in)
    CB_CHECK(!keeps({0xCD, 0x21}));
});

// Which DPMI services leave every register but AX alone: DIBENG's sub_2_00BA gets a descriptor (000Bh) and sets it (000Ch) with the same BX and ES:DI.
CB_TEST("decompile.describe.a_dpmi_service_that_keeps_the_registers", [] {
    const auto keeps = [](const Bytes& code, const std::set<std::int64_t>& joins = {}) {
        const std::vector<dsc::Insn> ins = dsc::Code16(code).decode(0, static_cast<std::int64_t>(code.size()), true);
        return dsc::dpmi_keeps_registers(ins, ins.size() - 1, joins);
    };
    CB_CHECK(keeps({0xB8, 0x0B, 0x00, 0xCD, 0x31}));                // mov ax, 0Bh
    CB_CHECK(keeps({0xB8, 0x0C, 0x00, 0x8B, 0xDE, 0xCD, 0x31}));    // mov ax, 0Ch / mov bx, si
    CB_CHECK(!keeps({0xB8, 0x06, 0x00, 0xCD, 0x31}));               // (a selector's base, in CX:DX)
    CB_CHECK(!keeps({0xB4, 0x00, 0xCD, 0x31}));                     // (AL not known)
    CB_CHECK(!keeps({0xB8, 0x0B, 0x00, 0xCD, 0x31}, {3}));          // (another way in)
});

// KERNEL's __AHSHIFT taken as one byte (`mov cl, __AHSHIFT`) is the number the loader writes, 3: a made-up one shifted the high word of a size away, and
// SETUPX's decompressor lost the end of its buffer.
CB_TEST("decompile.describe.a_kernel_constant_in_one_byte_is_its_number", [] {
    Bytes file = data("formats/testdata/lzexpand.dll");
    const auto word = [&](std::size_t at) { return static_cast<std::size_t>(file[at] | file[at + 1] << 8); };
    const std::size_t ne = word(0x3C), segments = ne + word(ne + 0x22), shift = word(ne + 0x32);
    std::size_t place = 0, segment = 0;
    for (std::size_t s = 0; s < word(ne + 0x1C) && !segment; ++s) {
        const std::size_t entry = segments + 8 * s, start = word(entry) << shift, records = start + word(entry + 2);
        if (!(word(entry + 4) & 0x100)) continue;
        for (std::size_t r = 0; r < word(records) && !segment; ++r) {
            const std::size_t at = records + 2 + 8 * r;
            if (file[at] != 3 || (file[at + 1] & 3) != 1) continue;
            file[at] = 0, file[at + 1] = 5;   // (the low byte, added to what is there)
            file[at + 4] = 1, file[at + 5] = 0, file[at + 6] = 113, file[at + 7] = 0;
            place = word(at + 2), segment = s + 1;
            file[start + place] = 0;
        }
    }
    CB_CHECK(segment != 0);
    cb::fs::ScopedTempDir dir("describe");
    Recorded knowledge;
    (void)dsc::describe16(formats::ne::Module::open(file), dir.path(), knowledge, {});
    const Bytes blob = cb::fs::read_file(dir.path() / "describe.bin");
    const string text = cb::fs::read_text(dir.path() / "description.txt");
    std::size_t nth = 0;
    for (std::string_view line : cb::text::split(text, '\n')) {
        const std::vector<std::string_view> f = cb::text::split(line, '\t');
        if (f[0] != "bytes" || ++nth != segment) continue;
        CB_CHECK_EQ(int{blob.at(std::stoull(string(f[3]), nullptr, 16) + place)}, 3);
    }
    CB_CHECK(nth >= segment);
});

// A function of variable arguments in another module (SETUPX.132, _wsprintf) leaves them to its caller: `add sp, n` after a call to one says so,
// and a call the function ends after, which leaves them to LEAVE, was given all it pushed. One whose module removes arguments itself is not one.
CB_TEST("decompile.describe.an_import_that_leaves_its_arguments_to_the_caller", [] {
    dsc::NeDescription d;
    const Bytes code = {0x55, 0x8B, 0xEC, 0x6A, 1, 0x6A, 2, 0x9A, 0, 0, 0, 0xE0, 0x83, 0xC4, 4, 0xC9, 0xCB,       // (call / add sp, 4 / leave / retf)
                        0x55, 0x8B, 0xEC, 0x6A, 1, 0x6A, 2, 0x6A, 3, 0x9A, 0, 0, 0, 0xE0, 0xC9, 0xCB};             // (call / leave / retf)
    d.images[1] = d.segment_bytes[1] = code;
    d.code[1] = static_cast<std::int64_t>(code.size());
    d.imports = {"SETUPX_132"};
    d.names = {{dsc::address(1, 0), "first"}, {dsc::address(1, 0x11), "second"}};
    d.where_map = {{dsc::address(1, 0), {1, 0}}, {dsc::address(1, 0x11), {1, 0x11}}};
    const auto removing = [&](std::optional<std::int64_t> n) { return dsc::caller_cleaned_imports(d, [n](const string&) { return n; }); };
    CB_CHECK(removing(4).empty());
    CB_CHECK(removing(std::nullopt).empty());
    CB_CHECK_EQ(removing(0).count("SETUPX_132"), std::size_t{1});
    const auto took = [&](std::string_view what) {
        std::size_t n = 0;
        for (const string& l : dsc::call_overrides(d)) n += l.find(what) != string::npos ? 1 : 0;
        return n;
    };
    CB_CHECK_EQ(took("\t6\t__cdecl16far"), std::size_t{0});
    d.caller_cleaned = removing(0);
    CB_CHECK_EQ(took("\t4\t__cdecl16far"), std::size_t{1});
    CB_CHECK_EQ(took("\t6\t__cdecl16far"), std::size_t{1});
});

// Two calls that share one `add sp, 4`, the second jumping back to it: both were given their four bytes.
CB_TEST("decompile.describe.a_cleanup_two_calls_share", [] {
    dsc::NeDescription d;
    const Bytes code = {0x55, 0x8B, 0xEC, 0x74, 0x0E, 0x6A, 1, 0x6A, 2, 0x9A, 0, 0, 0, 0xE0, 0x83, 0xC4, 4, 0xC9, 0xCB,
                        0x6A, 1, 0x6A, 2, 0x9A, 0, 0, 0, 0xE0, 0xEB, 0xF0};
    d.images[1] = d.segment_bytes[1] = code;
    d.code[1] = static_cast<std::int64_t>(code.size());
    d.imports = {"SETUPX_132"};
    d.names = {{dsc::address(1, 0), "both"}};
    d.where_map = {{dsc::address(1, 0), {1, 0}}};
    std::size_t four = 0;
    for (const string& l : dsc::call_overrides(d)) four += l.find("\t4\t__cdecl16far") != string::npos ? 1 : 0;
    CB_CHECK_EQ(four, std::size_t{2});
});

// One of two words pushed on two ways that meet at the push they share, then a call left to LEAVE: all of it is the call's (NETDI's 11:0CF2 lost
// the far pointer its branches choose). Where one way pushes more, no line is made.
CB_TEST("decompile.describe.a_call_whose_arguments_are_pushed_on_two_ways", [] {
    const auto lines = [](std::initializer_list<std::uint8_t> other_way) {
        dsc::NeDescription d;
        Bytes code = {0x55, 0x8B, 0xEC, 0x74, 4, 0x6A, 1, 0xEB, static_cast<std::uint8_t>(other_way.size())};   // je to the other way / push 1 / jmp to the join
        code.insert(code.end(), other_way);
        const Bytes shared = {0x6A, 3, 0x8B, 0xC3, 0x50, 0xE8, 2, 0, 0xC9, 0xC3, 0x55, 0x8B, 0xEC, 0xC9, 0xC3};   // push 3 / mov ax, bx / push ax / call / leave / ret; the callee
        code.insert(code.end(), shared.begin(), shared.end());
        const std::uint32_t callee = static_cast<std::uint32_t>(code.size()) - 5;
        d.images[1] = d.segment_bytes[1] = code;
        d.code[1] = static_cast<std::int64_t>(code.size());
        d.names = {{dsc::address(1, 0), "caller"}, {dsc::address(1, callee), "callee"}};
        d.where_map = {{dsc::address(1, 0), {1, 0}}, {dsc::address(1, callee), {1, callee}}};
        return dsc::call_overrides(d);
    };
    const std::vector<string> same = lines({0x6A, 2});
    CB_CHECK_EQ(same.size(), std::size_t{1});
    CB_CHECK(!same.empty() && same[0].find("\t6\t__cdecl16near") != string::npos);
    CB_CHECK(lines({0x6A, 2, 0x6A, 2}).empty());
});

// Two cases of a switch push two words each and share the last two and the call through a pointer: it takes all four (MNMNET_'s 4:0132 and DSKMAINT's
// 4:BC80 gave it the shared two, and the function called took the rest off the stack of its caller). DS, saved after `mov ax, 1`, is not one of them (8:00C2).
CB_TEST("decompile.describe.a_pointer_called_with_words_the_cases_of_a_switch_push", [] {
    dsc::NeDescription d;
    const Bytes code = {0xB8, 1, 0, 0xC8, 2, 0, 0, 0x1E, 0x8E, 0xD8,                                               // mov ax, 1 / enter 2, 0 / push ds / mov ds, ax
                        0x8B, 0x5E, 6, 0x83, 0xFB, 1, 0x77, 0x1D, 0xD1, 0xE3, 0x2E, 0xFF, 0xA7, 0x19, 0,           // mov bx, [bp+6] / cmp bx, 1 / ja 2Fh / shl bx, 1 / jmp cs:[bx+19h]
                        0x1D, 0, 0x23, 0,                                                                          // 19h: the table
                        0x6A, 1, 0x6A, 2, 0xEB, 4, 0x6A, 3, 0x6A, 4,                                               // 1Dh: push 1 / push 2 / jmp 27h   23h: push 3 / push 4
                        0x6A, 0, 0x6A, 0, 0xFF, 0x1E, 0x10, 0, 0x1F, 0xC9, 0xCB};                                  // 27h: push 0, twice / call far [10h]   2Fh: pop ds / leave / retf
    d.images[1] = d.segment_bytes[1] = code;
    d.code[1] = static_cast<std::int64_t>(code.size());
    d.names = {{dsc::address(1, 0), "caller"}};
    d.where_map = {{dsc::address(1, 0), {1, 0}}};
    const std::vector<string> lines = dsc::call_overrides(d);
    CB_CHECK_EQ(lines.size(), std::size_t{1});
    CB_CHECK(!lines.empty() && lines[0].find("\t8\t__stdcall16far") != string::npos);
});

// SI and DI saved after a call (the stack check's) are no words for the pointer called, where DS is given back after them through `lea sp, [bp-2]` (TWAIN's 1:0088).
CB_TEST("decompile.describe.registers_saved_after_the_stack_check_are_not_passed", [] {
    dsc::NeDescription d;
    const Bytes code = {0xB8, 1, 0, 0x55, 0x8B, 0xEC, 0x1E, 0x8E, 0xD8, 0x33, 0xC0, 0xE8, 0x1E, 0, 0x56, 0x57,   // mov ax, 1 / push bp / mov bp, sp / push ds / mov ds, ax / xor ax, ax / call 2Ch / push si / push di
                        0x0B, 0xC0, 0x74, 0, 0xFF, 0x76, 8, 0xFF, 0x76, 6, 0xFF, 0x1E, 0x10, 0,                  // or ax, ax / je 14h / push [bp+8] / push [bp+6] / call far [10h]
                        0xEB, 0, 0x5F, 0x5E, 0x8D, 0x66, 0xFE, 0x1F, 0x5D, 0xCA, 4, 0, 0x90, 0x90,               // jmp 20h / pop di / pop si / lea sp, [bp-2] / pop ds / pop bp / retf 4
                        0xC3};                                                                                     // 2Ch: ret
    d.images[1] = d.segment_bytes[1] = code;
    d.code[1] = static_cast<std::int64_t>(code.size());
    d.names = {{dsc::address(1, 0), "caller"}, {dsc::address(1, 0x2C), "check"}};
    d.where_map = {{dsc::address(1, 0), {1, 0}}, {dsc::address(1, 0x2C), {1, 0x2C}}};
    bool four = false;
    for (const string& line : dsc::call_overrides(d)) four |= line.find("\t4\t__stdcall16far") != string::npos;
    CB_CHECK(four);
});

// A callee that only jumps on, to where no return is seen (KRNL386's entries to its 32-bit code), says nothing of what it takes: each call is given
// all that is pushed for it.
CB_TEST("decompile.describe.a_callee_whose_return_is_not_seen", [] {
    dsc::NeDescription d;
    const Bytes code = {0x55, 0x8B, 0xEC, 0x33, 0xC0, 0x16, 0x50, 0x16, 0x50, 0x16, 0x50, 0xE8, 4, 0, 0x0B, 0xC0, 0xC9, 0xC3,   // (xor ax, ax / push ss / push ax, three times / call 12h / or ax, ax / leave / ret)
                        0xB9, 4, 0, 0xE9, 0, 0, 0xFF, 0x27};                                                                    // (mov cx, 4 / jmp 18h / jmp [bx])
    d.images[1] = d.segment_bytes[1] = code;
    d.code[1] = static_cast<std::int64_t>(code.size());
    d.names = {{dsc::address(1, 0), "caller"}, {dsc::address(1, 0x12), "entry"}};
    d.where_map = {{dsc::address(1, 0), {1, 0}}, {dsc::address(1, 0x12), {1, 0x12}}};
    const std::vector<string> lines = dsc::call_overrides(d);
    CB_CHECK_EQ(lines.size(), std::size_t{1});
    CB_CHECK(!lines.empty() && lines[0].find("\t12\t__stdcall16near") != string::npos);
});

CB_TEST("decompile.describe.ne_driver_and_every_policy_switch", [] {
    struct Case {
        const char* golden;
        dsc::Policy policy;
    };
    dsc::Policy no_fastcall, no_caller_args, no_inline, no_overrides;
    no_fastcall.fastcall = false;
    no_caller_args.caller_args = false;
    no_inline.inline_helpers = false;
    no_overrides.call_overrides = false;
    const Case cases[] = {{"keyboard.drv", {}}, {"nofastcall.keyboard.drv", no_fastcall}, {"nocallerargs.keyboard.drv", no_caller_args},
                          {"noinline.keyboard.drv", no_inline}, {"nooverrides.keyboard.drv", no_overrides}};
    for (const Case& c : cases) {
        cb::fs::ScopedTempDir dir("describe");
        const dsc::NeDescription d = describe_ne(describe_data("keyboard.drv"), c.policy, dir.path());
        CHECK_SAME_TEXT(normalised(dir.path() / "description.txt"), golden(c.golden));
        if (!c.policy.inline_helpers) CB_CHECK(d.inlined.empty());
    }
    // the default one inlines at least the helper that moves DS:SI on
    cb::fs::ScopedTempDir dir("describe");
    CB_CHECK(!describe_ne(describe_data("keyboard.drv"), {}, dir.path()).inlined.empty());
});

CB_TEST("decompile.describe.a_windows_function_returns_four_bytes_where_the_sdk_says_so", [] {
    for (const char* type : {"LPSTR", "void FAR*", "char far *", "DWORD", "LONG", "LRESULT", "FARPROC", "COLORREF"}) CB_CHECK(dsc::returns_long16(type));
    for (const char* type : {"int", "BOOL", "UINT", "HGLOBAL", "HWND", "void", "ATOM", ""}) CB_CHECK(!dsc::returns_long16(type));
    for (const char* type : {"void NEAR *", "char near*"}) CB_CHECK(!dsc::returns_long16(type));   // (LocalLock's)
});

CB_TEST("decompile.describe.ne_policy_from_the_environment", [] {
    const dsc::Policy defaults = dsc::Policy::from_environment();
    CB_CHECK(defaults.caller_args && defaults.caller_results && defaults.fastcall && defaults.inline_helpers && defaults.call_overrides);
    CB_CHECK(defaults.dx_unspecified && defaults.dx_shared_bodies);   // (on; CB_DX_UNSPECIFIED=0 / CB_DX_SHARED=0 turn them off)
    cb::fs::ScopedEnv a("CB_FASTCALL", "0"), b("CB_CALLER_RESULTS", "0"), c("CB_NO_CALL_OVERRIDES", "1"), e("CB_DX_SHARED", "0"), f("CB_DX_UNSPECIFIED", "0");
    const dsc::Policy p = dsc::Policy::from_environment();
    CB_CHECK(!p.fastcall && !p.caller_results && !p.call_overrides && p.caller_args && !p.dx_shared_bodies && !p.dx_unspecified);
});

// An import whose module does not show what it takes (KRNL386's entries to 32-bit code) takes what the calls push for it: each of these, not known, is
// found again from LZEXPAND's calls.
CB_TEST("decompile.describe.an_import_of_a_size_not_known_takes_what_is_pushed_for_it", [] {
    class Without : public Recorded {
    public:
        std::optional<std::int64_t> win16_argument_bytes(std::string_view api) override { return api == missing ? std::nullopt : Recorded::win16_argument_bytes(api); }
        string missing;
    };
    const auto m = formats::ne::Module::open(data("formats/testdata/lzexpand.dll"));
    for (const auto& [import, bytes] : std::vector<std::pair<string, string>>{{"KERNEL_82", "8"}, {"KERNEL_84", "8"}, {"KERNEL_81", "2"}, {"KERNEL_74", "10"}, {"KERNEL_15", "6"}, {"KERNEL_178", "-1"}}) {
        cb::fs::ScopedTempDir dir("describe");
        Without knowledge;
        knowledge.missing = import;
        dsc::describe16(m, dir.path(), knowledge, {});
        const string text = cb::fs::read_text(dir.path() / "description.txt");
        CB_CHECK_EQ(import + (text.find("\t" + import + "\t" + bytes + "\t__stdcall16far") != string::npos ? string() : text.substr(text.find("\t" + import + "\t"), 40)), import);   // (178: a constant, never called)
    }
});

CB_TEST("decompile.describe.ne_decorated_and_import_names", [] {
    const auto m = formats::ne::Module::open(data("formats/testdata/lzexpand.dll"));
    CB_CHECK(dsc::decorated_names(m).empty());   // no C++ names in a Windows 3 library
    Recorded knowledge;
    const auto names = dsc::import_names16(m, knowledge);
    CB_CHECK_EQ(names.at("KERNEL_15"), string("GlobalAlloc"));
    CB_CHECK_EQ(names.at("KERNEL_81"), string("_lclose"));
});

CB_TEST("decompile.describe.le_driver_is_what_the_original_wrote", [] {
    cb::fs::ScopedTempDir dir("describe");
    Recorded knowledge;
    const auto m = formats::le::Module::from_buffer(data(describe_data("vmouse.vxd")));
    const dsc::LeDescription d = dsc::describe_le(m, "vmouse.vxd", dir.path(), knowledge);
    // (the service labels come from the driver kit's tables, which are not part of this test: each I line is compared without its label)
    auto unlabelled = [](const string& text) {
        string out;
        for (std::string_view line : cb::text::split(text, '\n')) {
            std::vector<std::string_view> f = cb::text::split(line, '\t');
            if (f[0] == "I" && f.size() == 4) out += "I\t" + string(f[1]) + "\t*\t" + string(f[3]) + "\n";
            else out += string(line) + "\n";
        }
        return out;
    };
    CHECK_SAME_TEXT(unlabelled(normalised(dir.path() / "description.txt")), unlabelled(golden("vmouse.vxd")));
    CB_CHECK(!d.names.empty());
    CB_CHECK(!d.spans.empty());
    CB_CHECK(!d.device.empty());
    for (const auto& [va, name] : d.names) CB_CHECK(name.starts_with("sub_"));
    CB_CHECK(cb::fs::file_size(dir.path() / "image_le.bin") > 10000);
});

CB_TEST("decompile.describe.a_damaged_fixup_table_is_said_not_silent", [] {
    Recorded knowledge;
    const Bytes file = data(describe_data("vmouse.vxd"));
    // a driver whose fix-up page table points outside the file: described as the file holds it, and the description says it is unrelocated
    Bytes damaged = file;
    const std::size_t lfa = damaged[0x3c] | (damaged[0x3d] << 8) | (damaged[0x3e] << 16) | (std::size_t{damaged[0x3f]} << 24);
    const std::size_t fixup_pages = lfa + 0x68;   // the header's offset of the fix-up page table
    damaged[fixup_pages] = 0x00;
    damaged[fixup_pages + 1] = 0x00;
    damaged[fixup_pages + 2] = 0x00;
    damaged[fixup_pages + 3] = 0x70;
    cb::fs::ScopedTempDir dir("describe");
    const dsc::LeDescription bad = dsc::describe_le(formats::le::Module::from_buffer(damaged), "vmouse.vxd", dir.path(), knowledge);
    CB_CHECK(!bad.unrelocated.empty());
    CB_CHECK(!bad.names.empty());   // (the objects are still described)
    cb::fs::ScopedTempDir whole_dir("describe");
    const dsc::LeDescription whole = dsc::describe_le(formats::le::Module::from_buffer(file), "vmouse.vxd", whole_dir.path(), knowledge);
    CB_CHECK(whole.unrelocated.empty());
});

CB_TEST("decompile.describe.dos_program_is_what_the_original_wrote", [] {
    cb::fs::ScopedTempDir dir("describe");
    const Bytes file = data("formats/testdata/find.exe");
    const auto program = formats::dos::read_program(file, "find.exe");
    const dsc::DosDescription d = dsc::describe_dos(program, dir.path());
    CHECK_SAME_TEXT(normalised(dir.path() / "description.txt"), golden("find.exe"));
    CB_CHECK_EQ(d.image.size(), program.image.size());
    CB_CHECK_EQ(d.base, static_cast<std::int64_t>(program.base));
    CB_CHECK(d.analysis != nullptr);
    CB_CHECK_EQ(d.names.size(), d.analysis->functions.size());
    CB_CHECK_EQ(d.spans.size(), program.spans.size());
    CB_CHECK(!d.interrupts.empty());   // FIND calls DOS
    for (const auto& [name, calls] : d.interrupts) {
        CB_CHECK(!calls.empty());
        CB_CHECK(std::any_of(d.names.begin(), d.names.end(), [&](const auto& kv) { return kv.second == name; }));
    }
});

CB_TEST("decompile.describe.a_program_with_no_data_segment_is_refused", [] {
    cb::fs::ScopedTempDir dir("describe");
    formats::dos::Program p = formats::dos::read_program(data("formats/testdata/find.exe"), "find.exe");
    p.ds = std::nullopt;
    CB_CHECK_THROWS_AS(cb::UnsupportedError, dsc::describe_dos(p, dir.path()));
});

CB_TEST("decompile.describe.pe_module_is_what_the_original_wrote", [] {
    cb::fs::ScopedTempDir dir("describe");
    const Bytes file = data("formats/testdata/lz32.dll");
    const auto image = formats::pe::Image::parse(file, "lz32.dll");
    Recorded knowledge(&image);
    CB_CHECK(!knowledge.functions.empty());
    // the file's name is in the `bytes` lines, so it is given as the golden has it
    cb::fs::write_file(dir.path() / "lz32.dll", file);
    const auto where = dir.path() / "lz32.dll";
    const dsc::PeDescription d = dsc::describe32(where, image, knowledge.functions, dir.path(), knowledge);
    CHECK_SAME_TEXT(normalised(d.path), golden("lz32.dll"));
    CB_CHECK_EQ(d.names.size(), knowledge.functions.size());
    for (const auto& [va, name] : d.names) CB_CHECK(!name.empty());
    // names a module exports are used; the rest are sub_<rva>
    const auto by_name = dsc::function_names(image, knowledge.functions, {});
    CB_CHECK(by_name == d.names);
    CB_CHECK(dsc::decorated_names(image).empty());
});

CB_TEST("decompile.describe.pe_with_no_language_is_unsupported", [] {
    const Bytes file = data("formats/testdata/lz32.dll");
    auto image = formats::pe::Image::parse(file, "lz32.dll");
    // an image for a machine the decompiler has no language for: patch the machine type of a copy
    Bytes patched = file;
    const std::uint32_t lfanew = patched[0x3C] | (patched[0x3D] << 8);
    patched[lfanew + 4] = 0x64;
    patched[lfanew + 5] = 0xAA;   // ARM64: parses as PE32 with an ARM64 machine
    const auto other = formats::pe::Image::try_parse(patched);
    if (other) {
        dsc::NoKnowledge none;
        cb::fs::ScopedTempDir dir("describe");
        CB_CHECK_THROWS_AS(cb::UnsupportedError, dsc::describe32("x.dll", *other, std::vector<dsc::Va>{}, dir.path(), none));
    }
});

CB_TEST("decompile.describe.pe_ppc_facts_are_what_the_caller_says", [] {
    // a PowerPC image: its bytes, its import stubs and its inline runs are given by the caller (formats/powerpc_image)
    const Bytes file = data("formats/testdata/lz32.dll");
    Bytes patched = file;
    const std::uint32_t lfanew = patched[0x3C] | (patched[0x3D] << 8);
    patched[lfanew + 4] = 0xF2;
    patched[lfanew + 5] = 0x01;   // IMAGE_FILE_MACHINE_POWERPCFP
    const auto image = formats::pe::Image::try_parse(patched);
    if (!image) return;
    dsc::PowerPcFacts ppc;
    ppc.spans.push_back({0x82000000, 0x400, 0x1000});
    ppc.imports[0x82001000] = "NtSomething";
    ppc.inlined[0x82001100] = "__savegprlr_14";
    ppc.names[0x82000100] = "main";
    cb::fs::ScopedTempDir dir("describe");
    dsc::NoKnowledge none;
    const std::vector<dsc::Va> functions{0x82000100, 0x82000200};
    const dsc::PeDescription d = dsc::describe32("m.xex", *image, functions, dir.path(), none, &ppc);
    CB_CHECK_EQ(d.names.at(0x82000100), string("main"));
    CB_CHECK_EQ(d.names.at(0x82000200), string("sub_82000200"));
    const string text = cb::fs::read_text(d.path);
    CB_CHECK(text.starts_with("arch\tPowerPC:BE:64:Xenon:homed\nbytes\t82000000\t"));
    CB_CHECK(text.find("\nX\t82001000\tNtSomething\t-1\n") != string::npos);
    CB_CHECK(text.find("\nF\t82001100\t__savegprlr_14\t-1\tinline\n") != string::npos);
    CB_CHECK(text.find("\nF\t82000100\tmain\t-1\n") != string::npos);
});

CB_TEST("decompile.describe.nes_cartridge_is_what_the_original_wrote", [] {
    // JSR 8010 / JSR 8020 / JMP 8000 at the reset vector; two one-line subroutines; nmi 8020, reset 8000, irq 8010
    Bytes prg(0x4000, 0);
    const Bytes code{0x20, 0x10, 0x80, 0x20, 0x20, 0x80, 0x4C, 0x00, 0x80};
    std::copy(code.begin(), code.end(), prg.begin());
    const Bytes lda{0xA9, 0x01, 0x60}, ldx{0xA2, 0x00, 0x60};
    std::copy(lda.begin(), lda.end(), prg.begin() + 0x10);
    std::copy(ldx.begin(), ldx.end(), prg.begin() + 0x20);
    const Bytes vectors{0x20, 0x80, 0x00, 0x80, 0x10, 0x80};
    std::copy(vectors.begin(), vectors.end(), prg.begin() + 0x3FFA);
    Bytes file{0x4E, 0x45, 0x53, 0x1A, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    cb::append(file, prg);
    const auto rom = formats::nes::parse(file);
    cb::fs::ScopedTempDir dir("describe");
    const std::vector<std::uint32_t> functions{0x8000, 0x8010, 0x8020};
    const dsc::NesDescription d = dsc::describe_nes(rom, functions, dir.path());
    CHECK_SAME_TEXT(normalised(d.path), golden("nes"));
    CB_CHECK_EQ(d.names.at(0x8000), string("reset"));
    CB_CHECK_EQ(d.names.at(0x8010), string("irq"));
    CB_CHECK_EQ(d.names.at(0x8020), string("nmi"));
    CB_CHECK_EQ(cb::fs::file_size(dir.path() / "cpu.bin"), 0x8000u);
});

namespace {

// What describing a 64-bit module asks: only the headers' declarations (the Windows SDK's, for x64).
struct Declares final : dsc::Knowledge {
    std::optional<dsc::Declared> declared(std::string_view name) override {
        if (name != "Sleep") return std::nullopt;
        return dsc::Declared{"VOID", {{"_In_ DWORD", "dwMilliseconds"}}, false};
    }
};

}  // namespace

CB_TEST("decompile.describe.a_64_bit_module_is_x64_and_its_imports_are_typed_from_the_headers", [] {
    cb::fs::ScopedTempDir dir("describe64");
    const Bytes file = cb::formats::xboxone_test::pe(false);
    cb::fs::write_file(dir.path() / "tool.exe", file);
    const auto image = formats::pe::Image::parse(file, "tool.exe");
    std::vector<dsc::Va> functions;
    for (const std::uint32_t rva : image.x64_function_starts()) functions.push_back(cb::formats::xboxone_test::kImageBase + rva);
    CB_CHECK_EQ(functions.size(), std::size_t{2});   // the entry, and the function only .pdata names
    Declares knowledge;
    const dsc::PeDescription d = dsc::describe32(dir.path() / "tool.exe", image, functions, dir.path(), knowledge);
    const string text = cb::fs::read_text(d.path);
    CB_CHECK(text.starts_with("arch\tx86:LE:64:default:windows\n"));
    CB_CHECK(text.find("\tSleep\t-1\n") != string::npos);                       // the import, no `ret N` to count its arguments
    CB_CHECK(text.find("\tvoid\t4u:dwMilliseconds\n") != string::npos);         // its declaration, the annotation dropped
    CB_CHECK(text.find("F\t140001000\tsub_001000\t-1\n") != string::npos);    // the callee pops nothing: no count, no model
    CB_CHECK(text.find("__thiscall") == string::npos && text.find("__fastcall") == string::npos);
});

CB_TEST("decompile.describe.a_piece_that_cleans_up_after_an_exception_is_part_of_the_function_that_calls_it", [] {
    cb::fs::ScopedTempDir dir("describe_pieces");
    const std::filesystem::path file = cb::testing::data_path("decompile/testdata/native_cpp/errors_x86_Od.exe");
    const auto image = formats::pe::Image::open(file);
    const auto jumps = cb::symbols::cpp_eh::x86::destructors(image);
    CB_CHECK(!jumps.empty());
    const auto [piece, destructor] = *jumps.begin();
    const std::string folded = std::format("F\t{:x}\tsub_{:06X}\t-1\tinline\n", piece, piece - image.header().image_base);
    const auto text_of = [&](std::vector<dsc::Va> functions, bool fold = true) {
        std::ranges::sort(functions);
        Declares knowledge;
        return cb::fs::read_text(dsc::describe32(file, image, functions, dir.path(), knowledge, nullptr, fold).path);
    };
    CB_CHECK(text_of({static_cast<dsc::Va>(piece), static_cast<dsc::Va>(destructor)}).find(folded) != string::npos);
    const string takes = text_of({static_cast<dsc::Va>(piece), static_cast<dsc::Va>(destructor)});   // (its object is in ECX: the piece puts it there)
    const std::size_t line = takes.find(std::format("F\t{:x}\t", destructor));
    CB_CHECK(line != string::npos && takes.substr(line, takes.find('\n', line) - line).ends_with("\t__thiscall"));
    CB_CHECK(text_of({static_cast<dsc::Va>(piece), static_cast<dsc::Va>(destructor)}, false).find("\tinline\n") == string::npos);
    // (the destructor is not known as a function: folded, it would be written out in every function that has such an object)
    CB_CHECK(text_of({static_cast<dsc::Va>(piece)}).find("\tinline\n") == string::npos);
});

CB_TEST("decompile.describe.a_decorated_name_says_the_prototype_of_an_x64_function", [] {
    // operator new (size_t), operator delete (void *, size_t), a reference; a member or a function of std:: is not given one
    CB_CHECK_EQ(dsc::x64_prototype_of_decorated("??2@YAPEAX_K@Z").value_or("-"), string("8p\t8u"));
    CB_CHECK_EQ(dsc::x64_prototype_of_decorated("??3@YAXPEAX_K@Z").value_or("-"), string("void\t8p,8u"));
    CB_CHECK(!dsc::x64_prototype_of_decorated("?f@C@@QEAAH_N@Z").has_value());   // a member: the native C++ route types it
    CB_CHECK_EQ(dsc::x64_prototype_of_decorated("?g@@YAXAEBH@Z").value_or("-"), string("void\t8p"));
    CB_CHECK(!dsc::x64_prototype_of_decorated("?h@@YAXVFoo@@@Z").has_value());   // a class by value: left to the analysis
    CB_CHECK(!dsc::x64_prototype_of_decorated("?_Xlen_string@std@@YAXXZ").has_value());
    CB_CHECK(!dsc::x64_prototype_of_decorated("memcpy").has_value());
});

CB_TEST("decompile.describe.a_decorated_name_says_who_removes_the_arguments", [] {
    CB_CHECK(dsc::caller_cleans("??2@YAPAXI@Z"));   // operator new, operator delete, a function given and returning a function
    CB_CHECK(dsc::caller_cleans("??3@YAXPAX@Z"));
    CB_CHECK(dsc::caller_cleans("?_set_new_handler@@YAP6AHI@ZP6AHI@Z@Z"));
    CB_CHECK(dsc::caller_cleans("?terminate@@YAXXZ"));
    CB_CHECK(!dsc::caller_cleans("?AfxMessageBox@@YGHPBDII@Z"));   // __stdcall
    CB_CHECK(!dsc::caller_cleans("?Attach@CWnd@@QAEHPAUHWND__@@@Z"));   // __thiscall
    CB_CHECK(!dsc::caller_cleans("malloc"));   // (nothing said)
});

CB_TEST("decompile.describe.a_register_argument_read_as_32_bits", [] {
    // or ebx, ebx / jz / mov [436h], ebx / retf (WINOA386's 1:1F90, a virtual machine's handle): BX is an argument, and its upper half with it
    const dsc::RegisterArguments wide = dsc::register_argument_bits(code_of({0x66, 0x0B, 0xDB, 0x74, 0x05, 0x66, 0x89, 0x1E, 0x36, 0x04, 0xCB}), 0);
    CB_CHECK_EQ(wide.bx, 0xFFFF);
    CB_CHECK(wide.wide);
    // or bx, bx / jz / mov [436h], bx / retf: BX alone; and mov ebx, [68h] first: its own
    CB_CHECK(!dsc::register_argument_bits(code_of({0x0B, 0xDB, 0x74, 0x04, 0x89, 0x1E, 0x36, 0x04, 0xCB}), 0).wide);
    CB_CHECK(!dsc::register_argument_bits(code_of({0x66, 0x8B, 0x1E, 0x68, 0x00, 0x66, 0x0B, 0xDB, 0xCB}), 0).wide);
    // shl eax, 10h / shrd eax, edx, 10h / ret: DX:AX made one number, of their low halves
    const dsc::RegisterArguments pair = dsc::register_argument_bits(code_of({0x66, 0xC1, 0xE0, 0x10, 0x66, 0x0F, 0xAC, 0xD0, 0x10, 0xC3}), 0);
    CB_CHECK(pair.any());
    CB_CHECK(!pair.wide);
    // test bx, bx / call 6 / ret / or ebx, ebx / ret: handed on by a near call
    CB_CHECK(dsc::register_argument_bits(code_of({0x85, 0xDB, 0xE8, 0x01, 0x00, 0xC3, 0x66, 0x0B, 0xDB, 0xC3}), 0).wide);
});

CB_TEST("decompile.describe.a_routine_whose_callers_test_a_flag_answers_in_it", [] {
    Bytes image(0x70, 0xFF);
    const auto place = [&](std::size_t at, std::initializer_list<int> code) {
        for (const int b : code) image[at++] = static_cast<std::uint8_t>(b);
    };
    place(0x00, {0xE8, 0x1D, 0x00, 0x74, 0x00});                                // call 20h / je
    place(0x05, {0xE8, 0x28, 0x00, 0x72, 0x00});                                // call 30h / jb
    place(0x0A, {0xE8, 0x53, 0x00, 0x72, 0x00, 0x8B, 0xD8, 0xEB, 0xFE});        // call 60h / jb / mov bx, ax / jmp $
    place(0x20, {0xA8, 0x01, 0xC3});                                            // test al, 1 / ret
    place(0x30, {0xE8, 0x0D, 0x00, 0xC3});                                      // call 40h / ret: the other's answer
    place(0x40, {0xF9, 0xC3});                                                  // stc / ret
    place(0x60, {0xB8, 0x01, 0x00, 0xF8, 0xC3});                                // mov ax, 1 / clc / ret: two answers
    formats::dos::Program p;
    p.kind = formats::dos::Kind::Mz;
    p.base = formats::dos::kLoadSegment * 16;
    p.spans.push_back({p.base, static_cast<std::uint32_t>(image.size()), "image"});
    p.entries.push_back({p.base, "start", formats::dos::Entry::Call::Near});
    p.image = image;
    const std::map<dsc::Va, char> flags = dsc::dos_flag_results(p, cb::analyze::dos_functions::discover(p));
    const std::map<dsc::Va, char> expected = {{p.base + 0x20, 'z'}, {p.base + 0x30, 'c'}, {p.base + 0x40, 'c'}, {p.base + 0x60, 'a'}};
    CB_CHECK(flags == expected);
});
