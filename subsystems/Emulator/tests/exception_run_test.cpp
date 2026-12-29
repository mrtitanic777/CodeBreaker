// Tests of emulate/exception_run.hpp on hand-made code: a function with the frame a `__try` has, its handler run by an access to memory that is not there and
// by a call that raises, and rebuilds that do the same and something else.
#include "emulate/exception_run.hpp"

#include "core/testing.hpp"

using namespace cb;
namespace ex = cb::emulate::exceptions;

namespace {

constexpr std::uint32_t kAt = 0x401000, kSlot = 0x402000;

void put32(Bytes& code, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) code.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
}

// int f(int* p) { __try { Beep(); return *p; } __except (1) { return `caught`; } }  -- with a frame and a handler of its own:
//     f:       push ebp / mov ebp, esp / push handler / push fs:[0] / mov fs:[0], esp
//              call [Beep] / mov eax, [ebp+8] / mov eax, [eax]
//     out:     mov ecx, [ebp-8] / mov fs:[0], ecx / mov esp, ebp / pop ebp / ret 4
//     handler: mov ebp, [esp+8] / add ebp, 8 / lea esp, [ebp-8] / mov eax, caught / jmp out        (the frame is at ebp-8)
ex::Image module_with(std::uint32_t caught) {
    Bytes code = {0x55, 0x8B, 0xEC, 0x68};
    put32(code, kAt + 0x40);
    append(code, Bytes{0x64, 0xFF, 0x35, 0, 0, 0, 0, 0x64, 0x89, 0x25, 0, 0, 0, 0, 0xFF, 0x15});
    put32(code, kSlot);
    append(code, Bytes{0x8B, 0x45, 0x08, 0x8B, 0x00});
    const std::size_t out = code.size();
    append(code, Bytes{0x8B, 0x4D, 0xF8, 0x64, 0x89, 0x0D, 0, 0, 0, 0, 0x8B, 0xE5, 0x5D, 0xC2, 0x04, 0x00});
    code.resize(0x40, 0xCC);
    append(code, Bytes{0x8B, 0x6C, 0x24, 0x08, 0x83, 0xC5, 0x08, 0x8D, 0x65, 0xF8, 0xB8});
    put32(code, caught);
    append(code, Bytes{0xEB, static_cast<std::uint8_t>(out - (code.size() + 2))});
    code.resize(0x100, 0xCC);
    ex::Image image;
    image.low = kAt, image.high = kSlot + 0x100;
    image.parts.push_back({kAt, std::move(code), false});
    image.parts.push_back({kSlot, Bytes(0x100, 0), false});
    image.imports[kSlot] = "KERNEL32.dll!Beep";
    return image;
}

const std::vector<std::pair<std::uint32_t, std::uint32_t>> kOwn = {{kAt, kAt + 0x100}};

}  // namespace

CB_TEST("emulate.exception_run.handler", [] {
    const ex::Image image = module_with(7);
    // memory that is there: no exception
    ex::Outcome o = ex::run(image, kAt, {.arguments = {ex::kScratch}, .own = kOwn, .held = 5});
    CB_CHECK(o.end == ex::Outcome::End::Returned && o.result == 5 && o.taken == 8 && o.kept && o.raised == 0);
    CB_CHECK(o.calls == std::vector<std::string>{"Beep"});
    // memory that is not: the handler gives the result
    o = ex::run(image, kAt, {.arguments = {ex::kNowhere}, .own = kOwn});
    CB_CHECK(o.end == ex::Outcome::End::Returned && o.result == 7 && o.taken == 8 && o.kept && o.raised == 1 && o.handled == 1);
    // the call raises it
    o = ex::run(image, kAt, {.arguments = {ex::kScratch}, .own = kOwn, .raises = 1});
    CB_CHECK(o.result == 7 && o.handled == 1);
    // a call it has not got raises nothing
    o = ex::run(image, kAt, {.arguments = {ex::kScratch}, .own = kOwn, .raises = 2});
    CB_CHECK(o.result == 0 && o.raised == 0);
});

CB_TEST("emulate.exception_run.no_handler", [] {
    ex::Image image = module_with(7);
    // mov eax, [esp+4] / mov eax, [eax] / ret 4
    image.parts[0].bytes = {0x8B, 0x44, 0x24, 0x04, 0x8B, 0x00, 0xC2, 0x04, 0x00};
    const ex::Outcome o = ex::run(image, kAt, {.arguments = {ex::kNowhere}, .own = kOwn});
    CB_CHECK(o.end == ex::Outcome::End::Unhandled && o.raised == 1 && o.handled == 0);
    CB_CHECK(ex::run(image, kAt, {.arguments = {ex::kScratch}, .own = kOwn}).end == ex::Outcome::End::Returned);
});

CB_TEST("emulate.exception_run.compare", [] {
    const ex::Image image = module_with(7), same = module_with(7), other = module_with(8);
    const ex::Tried a = ex::compare({image, kAt, kOwn}, {same, kAt, kOwn}, ex::ways());
    CB_CHECK(a.difference.empty() && a.handled > 0 && a.handled < a.ways);
    // the handler gives something else: only a run that comes to it tells
    const ex::Tried b = ex::compare({image, kAt, kOwn}, {other, kAt, kOwn}, ex::ways());
    CB_CHECK(b.difference.find("result 7") != std::string::npos && b.difference.find("result 8") != std::string::npos);
    // ... and says nothing of a function that returns nothing
    CB_CHECK(ex::compare({image, kAt, kOwn}, {other, kAt, kOwn}, ex::ways(), false).difference.empty());
});

CB_TEST("emulate.exception_run.code_with_handlers", [] {
    // push ebp / mov ebp, esp / push -1 / push table / push handler / mov eax, fs:[0] / push eax / mov fs:[0], esp
    Bytes code = {0x55, 0x8B, 0xEC, 0x6A, 0xFF, 0x68};
    put32(code, kSlot);
    code.push_back(0x68);
    put32(code, kAt + 0x80);
    append(code, Bytes{0x64, 0xA1, 0, 0, 0, 0, 0x50, 0x64, 0x89, 0x25, 0, 0, 0, 0});
    code.resize(0x100, 0xCC);
    Bytes table;
    for (const std::uint32_t v : {0xFFFFFFFFu, kAt + 0x50, kAt + 0x56}) put32(table, v);
    table.resize(0x40);
    ex::Image image;
    image.low = kAt, image.high = kSlot + 0x40;
    image.parts.push_back({kAt, code, false});
    image.parts.push_back({kSlot, table, true});
    // (its filter is taken for a function that ends at 0x70)
    const auto end_of = [](std::uint32_t at) { return at < kAt + 0x50 ? kAt + 0x50 : kAt + 0x70; };
    CB_CHECK(ex::code_with_handlers(image, kAt, end_of) == std::pair(kAt, kAt + 0x70));
    image.parts[0].bytes.assign(0x100, 0x90);
    CB_CHECK(!ex::code_with_handlers(image, kAt, end_of).has_value());
});

CB_TEST("emulate.exception_run.a_note_for_a_debugger_is_not_compared", [] {
    // mov eax, [esp+4] / mov [at], eax / ret 4
    const auto writes = [](std::uint32_t at) {
        ex::Image image = module_with(7);
        Bytes code = {0x8B, 0x44, 0x24, 0x04, 0xA3};
        put32(code, at);
        append(code, Bytes{0xC2, 0x04, 0x00});
        image.parts[0].bytes = code;
        Bytes nlg;
        put32(nlg, 0x19930520);
        std::ranges::copy(nlg, image.parts[1].bytes.begin() + 0x40);   // _NLG_Destination: its number, and three more
        image.parts[1].compared = true;
        return ex::run(image, kAt, {.arguments = {5}, .own = kOwn}).memory;
    };
    CB_CHECK(writes(kSlot + 0x44).empty() && writes(kSlot + 0x4C).empty());
    CB_CHECK(!writes(kSlot + 0x40).empty() && !writes(kSlot + 0x50).empty());
});

CB_TEST("emulate.exception_run.a_call_by_way_of_a_stub", [] {
    // call [Beep] is call stub in another build, and the stub, outside the function, jmp [Beep]
    ex::Image stub = module_with(7);
    Bytes& code = stub.parts[0].bytes;
    const std::size_t call = 0x16;
    CB_CHECK(code[call] == 0xFF && code[call + 1] == 0x15);
    Bytes direct = {0xE8};
    put32(direct, static_cast<std::uint32_t>(0x80 - (call + 5)));
    direct.push_back(0x90);
    std::ranges::copy(direct, code.begin() + call);
    Bytes jump = {0xFF, 0x25};
    put32(jump, kSlot);
    std::ranges::copy(jump, code.begin() + 0x80);
    const std::vector<std::pair<std::uint32_t, std::uint32_t>> own = {{kAt, kAt + 0x80}};
    const ex::Outcome o = ex::run(stub, kAt, {.arguments = {ex::kScratch}, .own = own, .raises = 1});
    CB_CHECK(o.calls == std::vector<std::string>{"Beep"} && o.raised == 1 && o.handled == 1 && o.result == 7);
    CB_CHECK(ex::compare({module_with(7), kAt, kOwn}, {stub, kAt, own}, ex::ways()).difference.empty());
});
