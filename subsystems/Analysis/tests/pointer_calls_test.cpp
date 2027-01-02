// Tests of analyze/pointer_calls.hpp: small functions written by hand, each with calls through a pointer whose arguments the stack gives (or does not).
#include "analyze/pointer_calls.hpp"

#include "analyze/call_graph.hpp"
#include "analyze/test_image.hpp"
#include "core/testing.hpp"

namespace pointer_calls_test {

using namespace cb::analyze;
namespace pc = cb::analyze::pointer_calls;

constexpr Va kCode = 0x401000;

// `second`, `third`, `fourth`: where other functions begin behind the one asked about.
static std::map<Va, pc::Call> calls(const test::Asm& a, std::int64_t* arguments = nullptr, Va second = 0, Va third = 0, Va fourth = 0) {
    ImageSpec spec;
    spec.kind = ImageKind::Pe;
    spec.bits = 32;
    spec.flat = true;
    Span code;
    code.va = kCode;
    code.data = a.bytes();
    code.executable = true;
    code.initialised = static_cast<Va>(a.bytes().size());
    code.name = ".text";
    spec.spans.push_back(code);
    spec.functions.push_back({kCode, second != 0 ? second : a.here()});
    if (second != 0) spec.functions.push_back({second, third != 0 ? third : a.here()});
    if (third != 0) spec.functions.push_back({third, fourth != 0 ? fourth : a.here()});
    if (fourth != 0) spec.functions.push_back({fourth, a.here()});
    spec.roots.push_back(kCode);
    Image image(spec);
    const call_graph::Graph graph = call_graph::build(image);
    const conventions::Facts facts = conventions::functions(image, graph);
    return pc::of_function(image, kCode, facts, [](const std::string&) { return std::nullopt; }, arguments);
}


CB_TEST("analyze.pointer_calls.a_function_that_leaves_with_its_stack_as_it_came_says_what_its_call_removed", [] {
    test::Asm a(kCode);
    a.raw({0x83, 0xEC, 0x04});              // sub esp, 4
    a.raw({0x8D, 0x04, 0x24});              // lea eax, [esp]
    a.raw({0x6A, 0x07});                    // push 7            (pending for the call after)
    a.raw({0x50, 0x6A, 0x01});              // push eax / push 1
    const Va one = a.here();
    a.raw({0xFF, 0x52, 0x14});              // call [edx + 14h]
    a.raw({0x83, 0xC4, 0x04});              // add esp, 4        (so the call took all three)
    a.ret();
    const auto found = calls(a);
    CB_CHECK_EQ(found.size(), 1u);
    CB_CHECK_EQ(found.at(one).bytes, 12);
    CB_CHECK(found.at(one).alone);
    CB_CHECK(!found.at(one).caller_removes);
});

// VSASC8 of Windows NT 4: the compiler put the function's answer between the call and what removes the call's arguments.
CB_TEST("analyze.pointer_calls.a_c_function_whose_arguments_go_a_little_later", [] {
    test::Asm a(kCode);
    a.raw({0x8B, 0x4C, 0x24, 0x08});        // mov ecx, [esp + 8]
    a.raw({0x50, 0x52, 0x6A, 0x00});        // push eax / push edx / push 0
    const Va one = a.here();
    a.raw({0xFF, 0x51, 0x78});              // call [ecx + 78h]
    a.raw({0x66, 0x33, 0xC0});              // xor ax, ax
    a.raw({0x83, 0xC4, 0x0C});              // add esp, 12
    a.ret();
    const auto found = calls(a);
    CB_CHECK_EQ(found.at(one).bytes, 12);
    CB_CHECK(found.at(one).caller_removes);
});

// Two calls share what comes after them: `call [esi+1310h] / jmp L`, and at L `add esp, 8`. VSMSW of Windows NT 4.
CB_TEST("analyze.pointer_calls.calls_that_share_the_removal_of_their_arguments", [] {
    test::Asm a(kCode);
    a.raw({0x55, 0x8B, 0xEC, 0x56});                    // push ebp / mov ebp, esp / push esi
    a.raw({0x8B, 0x75, 0x08, 0x85, 0xF6});              // mov esi, [ebp + 8] / test esi, esi
    a.raw({0x74, 0x0C});                                // je (the other call)
    a.raw({0x6A, 0x02, 0x6A, 0x01});                    // push 2 / push 1
    const Va one = a.here();
    a.raw({0xFF, 0x96, 0x10, 0x13, 0x00, 0x00});        // call [esi + 1310h]
    a.raw({0xEB, 0x0A});                                // jmp L
    a.raw({0x6A, 0x04, 0x6A, 0x03});                    // push 4 / push 3
    const Va other = a.here();
    a.raw({0xFF, 0x96, 0x14, 0x13, 0x00, 0x00});        // call [esi + 1314h]
    a.raw({0x83, 0xC4, 0x08});                          // L: add esp, 8
    a.raw({0x33, 0xC0, 0x8D, 0x65, 0xFC, 0x5E, 0x5D});  // xor eax, eax / lea esp, [ebp - 4] / pop esi / pop ebp
    a.ret();
    const auto found = calls(a);
    for (const Va at : {one, other}) {
        CB_CHECK_EQ(found.at(at).bytes, 8);
        CB_CHECK(found.at(at).caller_removes);
    }
    CB_CHECK_EQ(found.at(one).field, 0x1310);
});

// What is pushed in front of a branch, and one call several ways lead to, each with its own arguments. VSMSW of Windows NT 4.
CB_TEST("analyze.pointer_calls.arguments_from_before_a_branch_and_from_every_way", [] {
    test::Asm a(kCode);
    a.raw({0x55, 0x8B, 0xEC, 0x56, 0x8B, 0x75, 0x08});  // push ebp / mov ebp, esp / push esi / mov esi, [ebp + 8]
    a.raw({0x85, 0xF6});                                // test esi, esi
    a.raw({0x74, 0x18});                                // je B
    a.raw({0xFF, 0x36, 0x6A, 0x01});                    // push [esi] / push 1
    a.raw({0x83, 0x7E, 0x04, 0x00});                    // cmp [esi + 4], 0
    a.raw({0x74, 0x0A});                                // je (push 8)
    a.raw({0x6A, 0x20});                                // push 20h
    const Va one = a.here();
    a.raw({0xFF, 0x96, 0xEC, 0x12, 0x00, 0x00});        // call [esi + 12ECh]
    a.raw({0xEB, 0x10});                                // jmp L
    a.raw({0x6A, 0x08});                                // push 8
    a.raw({0xEB, 0x06});                                // jmp S
    a.raw({0xFF, 0x36, 0x6A, 0x01, 0x6A, 0x06});        // B: push [esi] / push 1 / push 6
    const Va shared = a.here();
    a.raw({0xFF, 0x96, 0xF0, 0x12, 0x00, 0x00});        // S: call [esi + 12F0h]
    a.raw({0x83, 0xC4, 0x0C});                          // L: add esp, 0Ch
    a.raw({0x33, 0xC0, 0x8D, 0x65, 0xFC, 0x5E, 0x5D});  // xor eax, eax / lea esp, [ebp - 4] / pop esi / pop ebp
    a.ret();
    const auto found = calls(a);
    for (const Va at : {one, shared}) {
        CB_CHECK_EQ(found.at(at).bytes, 12);
        CB_CHECK(found.at(at).caller_removes);
    }
});

// A record is cleared between the arguments of a callback: ECX was the counter, nobody's object. VSW6 of Windows NT 4.
CB_TEST("analyze.pointer_calls.a_counter_is_no_object", [] {
    test::Asm a(kCode);
    a.raw({0x56, 0x57});                                // push esi / push edi
    a.raw({0x8B, 0x7C, 0x24, 0x10});                    // mov edi, [esp + 10h]
    a.raw({0xB9, 0x43, 0x04, 0x00, 0x00});              // mov ecx, 443h
    a.raw({0x33, 0xC0});                                // xor eax, eax
    a.raw({0x6A, 0x00});                                // push 0
    a.raw({0xF3, 0xAB});                                // rep stosd
    a.raw({0x8B, 0x44, 0x24, 0x10});                    // mov eax, [esp + 10h]
    a.raw({0x6A, 0x04, 0x50});                          // push 4 / push eax
    const Va at = a.here();
    a.raw({0xFF, 0x50, 0x14});                          // call [eax + 14h]
    a.raw({0x83, 0xC4, 0x0C});                          // add esp, 0Ch
    a.raw({0x5F, 0x5E});                                // pop edi / pop esi
    a.ret();
    const auto found = calls(a);
    CB_CHECK_EQ(found.at(at).bytes, 12);
    CB_CHECK(found.at(at).caller_removes);
    CB_CHECK(!found.at(at).object);
});

// The sums of a function may say nothing because of one call: the others are C functions all the same. DEBMP of Windows NT 4.
CB_TEST("analyze.pointer_calls.a_call_cleaned_up_after_is_a_c_function_beside_one_nobody_can_count", [] {
    test::Asm a(kCode);
    a.raw({0x55, 0x8B, 0xEC, 0x56});        // push ebp / mov ebp, esp / push esi
    a.raw({0x8B, 0x75, 0x08});              // mov esi, [ebp + 8]
    a.raw({0x6A, 0x02, 0x6A, 0x01});        // push 2 / push 1
    const Va one = a.here();
    a.raw({0xFF, 0xD6});                    // call esi
    a.raw({0x83, 0xC4, 0x08});              // add esp, 8
    a.raw({0x85, 0xF6});                    // test esi, esi
    a.raw({0x50, 0x74, 0x04});              // push eax / je (the other way)
    a.raw({0x6A, 0x03, 0xEB, 0x02});        // push 3 / jmp (the call)
    a.raw({0x6A, 0x04});                    // push 4
    a.raw({0xFF, 0xD6});                    // call esi
    a.raw({0x8D, 0x65, 0xFC, 0x5E, 0x5D});  // lea esp, [ebp - 4] / pop esi / pop ebp
    a.ret();
    const auto found = calls(a);
    CB_CHECK_EQ(found.at(one).bytes, 8);
    CB_CHECK(found.at(one).caller_removes);
});

// ... and the room of the function's own variables that goes there says nothing of the kind.
CB_TEST("analyze.pointer_calls.room_for_variables_that_goes_after_a_call_is_no_argument", [] {
    test::Asm a(kCode);
    a.raw({0x83, 0xEC, 0x0C});              // sub esp, 12
    a.raw({0x50, 0x52, 0x6A, 0x00});        // push eax / push edx / push 0
    const Va one = a.here();
    a.raw({0xFF, 0x51, 0x78});              // call [ecx + 78h]
    a.raw({0x66, 0x33, 0xC0});              // xor ax, ax
    a.raw({0x83, 0xC4, 0x0C});              // add esp, 12
    a.ret();
    const auto found = calls(a);
    CB_CHECK_EQ(found.at(one).bytes, 12);
    CB_CHECK(!found.at(one).caller_removes);
});

static std::map<Va, std::int64_t> counted(const test::Asm& a) {
    ImageSpec spec;
    spec.kind = ImageKind::Pe;
    spec.bits = 32;
    spec.flat = true;
    Span code;
    code.va = kCode;
    code.data = a.bytes();
    code.executable = true;
    code.initialised = static_cast<Va>(a.bytes().size());
    code.name = ".text";
    spec.spans.push_back(code);
    spec.functions.push_back({kCode, a.here()});
    spec.roots.push_back(kCode);
    Image image(spec);
    return pc::counted_calls(image.function(kCode));
}

static bool word(const test::Asm& a) {
    ImageSpec spec;
    spec.kind = ImageKind::Pe;
    spec.bits = 32;
    spec.flat = true;
    Span code;
    code.va = kCode;
    code.data = a.bytes();
    code.executable = true;
    code.initialised = static_cast<Va>(a.bytes().size());
    code.name = ".text";
    spec.spans.push_back(code);
    spec.functions.push_back({kCode, a.here()});
    spec.roots.push_back(kCode);
    Image image(spec);
    return pc::returns_a_word(image.function(kCode));
}

// `mov edi, [first]` or `mov edi, [second]`, then a call of EDI: what `removes` says each of the two takes off the stack decides.
static std::map<Va, pc::Call> one_of_two(std::optional<std::int64_t> removes, Va& site) {
    constexpr Va kFirst = 0x500000, kSecond = 0x500004;
    test::Asm a(kCode);
    a.raw({0x85, 0xC0, 0x74, 0x08});                    // test eax, eax / je +8
    a.raw({0x8B, 0x3D, 0x00, 0x00, 0x50, 0x00});        // mov edi, [500000h]
    a.raw({0xEB, 0x06});                                // jmp +6
    a.raw({0x8B, 0x3D, 0x04, 0x00, 0x50, 0x00});        // mov edi, [500004h]
    a.raw({0x6A, 0x01, 0x6A, 0x02});                    // push 1 / push 2
    site = a.here();
    a.raw({0xFF, 0xD7});                                // call edi
    a.raw({0x83, 0xC4, 0x08});                          // add esp, 8
    a.ret();
    ImageSpec spec;
    spec.kind = ImageKind::Pe;
    spec.bits = 32;
    spec.flat = true;
    Span code;
    code.va = kCode;
    code.data = a.bytes();
    code.executable = true;
    code.initialised = static_cast<Va>(a.bytes().size());
    code.name = ".text";
    spec.spans.push_back(code);
    spec.functions.push_back({kCode, a.here()});
    spec.roots.push_back(kCode);
    spec.imports = {{kFirst, "MSVCRT!strncmp"}, {kSecond, "MSVCRT!_strnicmp"}};
    Image image(spec);
    const conventions::Facts facts = conventions::functions(image, call_graph::build(image));
    return pc::of_function(image, kCode, facts, [&](const std::string&) { return removes; });
}

CB_TEST("analyze.pointer_calls.a_register_that_holds_one_of_two_functions", [] {
    Va site = 0;
    const auto c = one_of_two(0, site);
    CB_CHECK(c.contains(site));
    if (c.contains(site)) CB_CHECK(c.at(site).bytes == 8 && c.at(site).caller_removes);
    CB_CHECK(!one_of_two(8, site).contains(site));   // (each takes off its own)
});

// SHELL32 of Windows NT 4, RegItems_AddToShellFolder: ECX only points at where the object is, and the object is pushed. The count was left out, and what the
// function reads by ESP after the call was four bytes off.
CB_TEST("analyze.pointer_calls.a_pointer_read_from_where_ecx_points_is_not_the_table_of_an_object_in_ecx", [] {
    test::Asm pushed(kCode);
    pushed.raw({0x8B, 0x4C, 0x24, 0x04, 0x8B, 0x01});   // mov ecx, [esp + 4] / mov eax, [ecx]
    pushed.raw({0x50, 0x8B, 0x00});                     // push eax / mov eax, [eax]
    const Va one = pushed.here();
    pushed.raw({0xFF, 0x50, 0x04, 0xC2, 0x04, 0x00});   // call [eax + 4] / ret 4
    const auto c = calls(pushed);
    CB_CHECK(c.contains(one));
    if (c.contains(one)) CB_CHECK(c.at(one).bytes == 4 && !c.at(one).object && !c.at(one).method);
    test::Asm method(kCode);
    method.raw({0x8B, 0x4C, 0x24, 0x04, 0x8B, 0x01});   // mov ecx, [esp + 4] / mov eax, [ecx]
    method.raw({0x8B, 0x40, 0x14});                     // mov eax, [eax + 14h]
    const Va two = method.here();
    method.raw({0xFF, 0xD0, 0xC2, 0x04, 0x00});         // call eax / ret 4
    const auto m = calls(method);
    CB_CHECK(m.contains(two));
    if (m.contains(two)) CB_CHECK(m.at(two).bytes == 0 && m.at(two).object);
    test::Asm global(kCode);   // Pinball's FlipperRebounderControl1: the object is a variable of the program
    global.raw({0xA1, 0x00, 0x00, 0x50, 0x00, 0x8B, 0x00});         // mov eax, [500000h] / mov eax, [eax]
    global.raw({0x6A, 0x09, 0x8B, 0x0D, 0x00, 0x00, 0x50, 0x00});   // push 9 / mov ecx, [500000h]
    const Va three = global.here();
    global.raw({0xFF, 0x10, 0xC3});                                 // call [eax] / ret
    const auto g = calls(global);
    CB_CHECK(g.contains(three));
    if (g.contains(three)) CB_CHECK(g.at(three).bytes == 4 && g.at(three).method);
});

// VSW6 of Windows NT 4: mGetByte's caller reads AX through a pointer, and with a byte returned the codes of a Word document came out as others.
CB_TEST("analyze.pointer_calls.a_byte_widened_to_the_two_bytes_returned", [] {
    test::Asm wide(kCode);
    wide.raw({0x66, 0x0F, 0xB6, 0x01});     // movzx ax, byte [ecx]
    wide.raw({0x5E});                       // pop esi
    wide.ret();
    CB_CHECK(word(wide));
    test::Asm whole(kCode);
    whole.raw({0x0F, 0xB6, 0x01});          // movzx eax, byte [ecx]
    whole.ret();
    CB_CHECK(!word(whole));
    test::Asm byte(kCode);
    byte.raw({0x8A, 0x01});                 // mov al, [ecx]
    byte.ret();
    CB_CHECK(!word(byte));
    test::Asm two(kCode);
    two.raw({0x74, 0x05});                  // je to the second way out
    two.raw({0x66, 0x0F, 0xB6, 0x01});      // movzx ax, byte [ecx]
    two.ret();
    two.raw({0x8A, 0x01});                  // mov al, [ecx]
    two.ret();
    CB_CHECK(!word(two));
});

// The C library is called through a register, with a pointer left in ECX: the caller removes what it pushed, so it is no method. FINDSTR of Windows NT 4.
CB_TEST("analyze.pointer_calls.a_c_function_whatever_ecx_holds", [] {
    test::Asm a(kCode);
    a.raw({0x55, 0x8B, 0xEC, 0x53, 0x56});              // push ebp / mov ebp, esp / push ebx / push esi
    a.raw({0x8B, 0x5D, 0x08, 0x8B, 0x75, 0x0C});        // mov ebx, [ebp + 8] / mov esi, [ebp + 0Ch]
    a.raw({0x8B, 0x4D, 0x10, 0x89, 0x01});              // mov ecx, [ebp + 10h] / mov [ecx], eax
    a.raw({0x6A, 0x01, 0x56});                          // push 1 / push esi
    const Va one = a.here();
    a.raw({0xFF, 0xD3, 0x83, 0xC4, 0x08});              // call ebx / add esp, 8
    a.raw({0x6A, 0x02, 0x8B, 0xCE});                    // push 2 / mov ecx, esi
    const Va two = a.here();
    a.raw({0xFF, 0xD3, 0x83, 0xC4, 0x04});              // call ebx / add esp, 4
    a.raw({0x5E, 0x5B, 0x5D});                          // pop esi / pop ebx / pop ebp
    a.ret();
    const auto found = calls(a);
    for (const auto& [at, bytes] : {std::pair{one, 8}, std::pair{two, 4}}) {
        CB_CHECK_EQ(found.at(at).bytes, bytes);
        CB_CHECK(found.at(at).caller_removes && !found.at(at).object && !found.at(at).method);
    }
});

CB_TEST("analyze.pointer_calls.functions_of_no_arguments", [] {
    for (const char* name : {"__p__iob", "__p___argc", "_errno", "__doserrno"}) CB_CHECK(pc::takes_nothing(name));
    for (const char* name : {"fprintf", "_iob", "strerror", "__getmainargs"}) CB_CHECK(!pc::takes_nothing(name));
});

// Two calls share what is pushed before the branch to them: each has all of it. Notepad of Windows NT 4, which searched upward with a wcsncmp given nothing.
CB_TEST("analyze.pointer_calls.what_is_pushed_before_a_branch_is_both_calls", [] {
    test::Asm a(kCode);
    a.raw({0x55, 0x8B, 0xEC, 0x56, 0x57});              // push ebp / mov ebp, esp / push esi / push edi
    a.raw({0x83, 0x7D, 0x14, 0x00, 0x57, 0x56, 0x53});  // cmp [ebp + 14h], 0 / push edi / push esi / push ebx
    a.raw({0x74, 0x12});                                // je (the other)
    const Va one = a.here();
    a.raw({0xFF, 0x15, 0x00, 0x30, 0x40, 0x00});        // call [403000h]
    a.raw({0x83, 0xC4, 0x0C});                          // add esp, 0Ch
    a.raw({0x33, 0xC0, 0x5F, 0x5E, 0x8B, 0xE5, 0x5D});  // xor eax, eax / pop edi / pop esi / mov esp, ebp / pop ebp
    a.raw({0xC3, 0x90});                                // ret / nop
    const Va other = a.here();
    a.raw({0xFF, 0x15, 0x04, 0x30, 0x40, 0x00});        // call [403004h]
    a.raw({0xEB, 0xEC});                                // jmp (the same add esp, 0Ch)
    const auto found = counted(a);
    CB_CHECK_EQ(found.contains(one) ? found.at(one) : 0, 12);
    CB_CHECK_EQ(found.contains(other) ? found.at(other) : 0, 12);
});

// ROUTE of Windows NT 4: four pushes, `call PutMsg / add esp, 10h`. What is pushed before another call, or where another way comes in, is not counted.
CB_TEST("analyze.pointer_calls.a_call_cleaned_up_right_after_says_its_own_count", [] {
    test::Asm a(kCode);
    a.raw({0x51});                                            // push ecx        (room for a local)
    a.raw({0x50, 0x68, 0x16, 0x27, 0x00, 0x00, 0x6A, 0x02});  // push eax / push 2716h / push 2
    const Va one = a.here();
    a.raw({0xE8, 0x00, 0x00, 0x00, 0x00, 0x83, 0xC4, 0x0C});  // call / add esp, 0Ch
    a.raw({0x6A, 0x01});                                      // push 1
    const Va two = a.here();
    a.raw({0xFF, 0x15, 0x00, 0x20, 0x40, 0x00, 0x85, 0xC0, 0x59});   // call [402000h] / test eax, eax / pop ecx
    a.raw({0x6A, 0x05});                                      // push 5          (taken off with the next call's)
    a.raw({0xE8, 0x00, 0x00, 0x00, 0x00, 0x6A, 0x06});        // call / push 6
    a.raw({0xE8, 0x00, 0x00, 0x00, 0x00, 0x83, 0xC4, 0x08});  // call / add esp, 8
    a.raw({0x6A, 0x07, 0x74, 0x02, 0x6A, 0x08});              // push 7 / je in / push 8
    a.raw({0xE8, 0x00, 0x00, 0x00, 0x00, 0x83, 0xC4, 0x08});  // in: call / add esp, 8
    a.raw({0x6A, 0x09, 0x74, 0x0A, 0x6A, 0x0A});              // push 9 / je out / push 10
    const Va last = a.here();
    a.raw({0xE8, 0x00, 0x00, 0x00, 0x00, 0x83, 0xC4, 0x08});  // call / add esp, 8  (the branch was not taken: both are its)
    a.raw({0x59});
    a.ret();
    const auto found = counted(a);
    CB_CHECK_EQ(found.size(), 3u);
    CB_CHECK_EQ(found.at(last), 8);
    CB_CHECK_EQ(found.at(one), 12);
    CB_CHECK_EQ(found.at(two), 4);
});

// WKSVIEW's `xbseek(file, -1, 1)`: the file is pushed before a test, the rest where the test jumps to, and nothing else leads there.
CB_TEST("analyze.pointer_calls.what_was_pushed_before_the_one_jump_that_leads_there_counts", [] {
    for (const bool joined : {false, true}) {
        test::Asm a(kCode);
        a.raw({0x56, 0x85, 0xC0, 0x78, static_cast<std::uint8_t>(joined ? 0x02 : 0x05)});   // push esi / test eax, eax / js there
        if (joined) a.raw({0x85, 0xD2});                          // test edx, edx       (and the way on leads there as well)
        else a.raw({0x59, 0xC3, 0x90, 0x90, 0x90});               // pop ecx / ret
        a.raw({0x6A, 0x01, 0x6A, 0x03});                          // there: push 1 / push 3
        const Va one = a.here();
        a.raw({0xE8, 0x00, 0x00, 0x00, 0x00, 0x83, 0xC4, 0x0C});  // call / add esp, 0Ch
        a.ret();
        const auto found = counted(a);
        CB_CHECK_EQ(found.contains(one), !joined);
        if (!joined) CB_CHECK_EQ(found.at(one), 12);
    }
});

CB_TEST("analyze.pointer_calls.two_calls_in_a_row_with_all_pushed_before_the_first_share_a_sum", [] {
    test::Asm a(kCode);
    a.raw({0x6A, 0x07, 0x6A, 0x01});        // push 7 / push 1
    const Va one = a.here();
    a.raw({0xFF, 0x52, 0x14});              // call [edx + 14h]
    a.raw({0x85, 0xC0, 0x74, 0x04});        // test eax, eax / je out
    a.raw({0x90, 0x90, 0x90, 0x90});
    const Va two = a.here();
    a.raw({0xFF, 0x52, 0x18});              // out: call [edx + 18h]
    a.ret();
    const auto found = calls(a);
    CB_CHECK_EQ(found.size(), 2u);
    // (nothing but the sum is known, and what is pushed before each, 8 and 0, comes to it: not said to be sure)
    CB_CHECK_EQ(found.at(one).bytes, 8);
    CB_CHECK_EQ(found.at(two).bytes, 0);
    CB_CHECK(!found.at(one).alone);
});

CB_TEST("analyze.pointer_calls.calls_that_share_a_sum_take_what_is_pushed_before_each_and_saved_registers_are_no_arguments", [] {
    test::Asm a(kCode);
    a.raw({0x55, 0x8B, 0xEC, 0x56, 0x57});  // push ebp / mov ebp, esp / push esi / push edi
    a.raw({0x6A, 0x01, 0x6A, 0x02});        // push 1 / push 2
    const Va one = a.here();
    a.raw({0xFF, 0x52, 0x14});              // call [edx + 14h]
    a.raw({0x6A, 0x03});                    // push 3
    const Va two = a.here();
    a.raw({0xFF, 0x52, 0x18});              // call [edx + 18h]
    a.raw({0x5F, 0x5E, 0x8B, 0xE5, 0x5D});  // pop edi / pop esi / mov esp, ebp / pop ebp
    a.ret();
    const auto found = calls(a);
    CB_CHECK_EQ(found.at(one).bytes, 8);
    CB_CHECK_EQ(found.at(two).bytes, 4);
});

CB_TEST("analyze.pointer_calls.a_kept_register_pushed_as_an_argument_is_one_and_the_ways_out_may_lie_apart", [] {
    test::Asm a(kCode);
    a.raw({0x56, 0x8B, 0x74, 0x24, 0x0C});  // push esi / mov esi, [esp + 0Ch]
    a.raw({0x85, 0xF6, 0x74, 0x14});        // test esi, esi / je none
    a.raw({0x56, 0x8B, 0x06});              // push esi / mov eax, [esi]
    const Va one = a.here();
    a.raw({0xFF, 0x50, 0x04});              // call [eax + 4]
    a.raw({0x8B, 0x44, 0x24, 0x08});        // mov eax, [esp + 8]
    a.raw({0x50, 0x8B, 0x30});              // push eax / mov esi, [eax]
    const Va two = a.here();
    a.raw({0xFF, 0x56, 0x1C});              // call [esi + 1Ch]
    a.raw({0x5E, 0xC2, 0x08, 0x00});        // pop esi / ret 8
    a.raw({0x5E, 0xC2, 0x08, 0x00});        // none: pop esi / ret 8
    const auto found = calls(a);
    CB_CHECK_EQ(found.at(one).bytes, 4);
    CB_CHECK_EQ(found.at(two).bytes, 4);
    CB_CHECK(!found.at(one).object);
});

CB_TEST("analyze.pointer_calls.an_argument_read_by_esp_behind_a_call_is_one_of_the_function_s_own", [] {
    test::Asm a(kCode);
    a.raw({0x56});                          // push esi
    a.raw({0x8B, 0x74, 0x24, 0x08});        // mov esi, [esp + 8]     (its first)
    a.raw({0x56});                          // push esi
    a.raw({0xFF, 0x52, 0x14});              // call [edx + 14h]
    a.raw({0x83, 0xC4, 0x04});              // add esp, 4
    a.raw({0x8B, 0x44, 0x24, 0x0C});        // mov eax, [esp + 0Ch]   (its second)
    a.raw({0x5E});                          // pop esi
    a.ret();
    std::int64_t arguments = 0;
    (void)calls(a, &arguments);
    CB_CHECK_EQ(arguments, 8);
});

CB_TEST("analyze.pointer_calls.a_c_function_and_a_method_that_takes_its_object_in_ecx_are_marked", [] {
    test::Asm a(kCode);
    a.raw({0x6A, 0x01, 0x6A, 0x02});        // push 1 / push 2
    const Va one = a.here();
    a.raw({0xFF, 0xD0});                    // call eax
    a.raw({0x83, 0xC4, 0x08});              // add esp, 8
    a.raw({0x8B, 0xCE, 0x8B, 0x11});        // mov ecx, esi / mov edx, [ecx]
    const Va two = a.here();
    a.raw({0xFF, 0x52, 0x18});              // call [edx + 18h]
    a.ret();
    const auto found = calls(a);
    CB_CHECK_EQ(found.at(one).bytes, 8);
    CB_CHECK(found.at(one).caller_removes);
    CB_CHECK(!found.at(one).object);
    CB_CHECK(found.at(two).object);
    CB_CHECK(!found.at(one).method && found.at(two).method);
});

// DISK.SYS of Windows NT 4.0 asks the HAL to look at a disk's first sector, `HalExamineMBR(disk, size, 55h, &found)`, through the HAL's table.
CB_TEST("analyze.pointer_calls.arguments_in_registers_that_nothing_else_reads_are_the_calls", [] {
    test::Asm a(kCode);
    a.raw({0x55, 0x8B, 0xEC});              // push ebp / mov ebp, esp
    a.raw({0x50, 0x6A, 0x55});              // push eax / push 55h
    a.raw({0x8B, 0x51, 0x14, 0x8B, 0x0F});  // mov edx, [ecx + 14h] / mov ecx, [edi]
    const Va both = a.here();
    a.raw({0xFF, 0x50, 0x14});              // call [eax + 14h]
    a.raw({0x8B, 0xCE});                    // mov ecx, esi
    const Va first = a.here();
    a.raw({0xFF, 0x96, 0x24, 0x01, 0, 0});  // call [esi + 124h]
    a.raw({0x8B, 0x17, 0x8B, 0x0E, 0x52, 0x51});   // mov edx, [edi] / mov ecx, [esi] / push edx / push ecx
    const Va pushed = a.here();
    a.raw({0xFF, 0xD0});                    // call eax
    a.raw({0x6A, 0x01, 0x6A, 0x02, 0x8B, 0xCE});   // push 1 / push 2 / mov ecx, esi
    const Va cleaned = a.here();
    a.raw({0xFF, 0xD0, 0x83, 0xC4, 0x08});  // call eax / add esp, 8
    a.raw({0x59});                          // pop ecx
    const Va popped = a.here();
    a.raw({0xFF, 0xD0, 0xC9});              // call eax / leave
    a.ret();
    const auto found = calls(a);
    CB_CHECK_EQ(found.at(both).registers, 2);
    CB_CHECK_EQ(found.at(both).bytes, 8);
    CB_CHECK_EQ(found.at(first).registers, 1);
    CB_CHECK_EQ(found.at(pushed).registers + found.at(cleaned).registers + found.at(popped).registers, 0);
});

// GDI32's BFF40940 looks at the character it takes from a list before it hands it over in EDX; the one it counts up goes there unseen.
CB_TEST("analyze.pointer_calls.a_call_through_the_same_variable_takes_the_same_registers", [] {
    const auto second = [](std::uint8_t slot) {
        test::Asm a(kCode);
        a.raw({0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x08});         // push ebp / mov ebp, esp / sub esp, 8
        a.raw({0x89, 0x4D, 0xFC});                           // mov [ebp - 4], ecx
        a.raw({0x57, 0x8B, 0xD6, 0x8B, 0xCB});               // push edi / mov edx, esi / mov ecx, ebx
        a.raw({0xFF, 0x55, 0xFC});                           // call [ebp - 4]
        a.raw({0x66, 0x8B, 0x16, 0x66, 0x83, 0xFA, 0xFF});   // mov dx, [esi] / cmp dx, -1
        a.raw({0x74, 0x06, 0x57, 0x8B, 0xCB});               // je the leave / push edi / mov ecx, ebx
        const Va at = a.here();
        a.raw({0xFF, 0x55, slot, 0xC9});                     // call [ebp + slot] / leave
        a.ret();
        return calls(a).at(at).registers;
    };
    CB_CHECK_EQ(second(0xFC), 2);
    CB_CHECK_EQ(second(0xF8), 1);   // another variable
});

// OLEAUT32's 7FEFA2DD: written without the object, the call gave the method an address on the stack, and REGSVR32 crashed.
CB_TEST("analyze.pointer_calls.an_object_in_ecx_since_the_entry_is_handed_over", [] {
    test::Asm a(kCode);
    a.raw({0x83, 0xEC, 0x04, 0x56});        // sub esp, 4 / push esi
    a.raw({0x8B, 0xF1});                    // mov esi, ecx
    a.raw({0x83, 0x79, 0x5C, 0x01});        // cmp [ecx + 5Ch], 1
    a.raw({0x7D, 0x09});                    // jge out
    a.raw({0x8D, 0x44, 0x24, 0x04, 0x50});  // lea eax, [esp + 4] / push eax
    a.raw({0x8B, 0x06});                    // mov eax, [esi]
    const Va one = a.here();
    a.raw({0xFF, 0x10});                    // call [eax]
    a.raw({0x5E, 0x83, 0xC4, 0x04});        // out: pop esi / add esp, 4
    a.ret();
    const auto found = calls(a);
    CB_CHECK_EQ(found.at(one).bytes, 4);
    CB_CHECK(found.at(one).object && found.at(one).method);
});

CB_TEST("analyze.pointer_calls.an_object_that_is_pushed_or_no_longer_in_ecx_is_not_handed_over_there", [] {
    test::Asm a(kCode);
    a.raw({0x56, 0x8B, 0xF1});              // push esi / mov esi, ecx
    a.raw({0x85, 0xF6, 0x74, 0x0B});        // test esi, esi / je out
    a.raw({0x56, 0x8B, 0x06});              // push esi / mov eax, [esi]       (a COM method: its object is the first argument)
    const Va one = a.here();
    a.raw({0xFF, 0x50, 0x04});              // call [eax + 4]
    a.raw({0x8B, 0x06});                    // mov eax, [esi]                  (the call left something else in ECX)
    const Va two = a.here();
    a.raw({0xFF, 0x50, 0x08});              // call [eax + 8]
    a.raw({0x5E});                          // out: pop esi
    a.ret();
    const auto found = calls(a);
    CB_CHECK_EQ(found.at(one).bytes, 4);
    CB_CHECK(!found.at(one).object && !found.at(one).method);
    CB_CHECK(!found.at(two).object && !found.at(two).method);
});

// Windows NT 4.0's Task Manager calls a method of each of its pages: on the second round of the loop EAX was no longer known as the table of ECX.
CB_TEST("analyze.pointer_calls.an_object_out_of_a_list_in_a_loop_is_handed_over", [] {
    test::Asm a(kCode);
    a.raw({0x56, 0xBE, 0x00, 0x30, 0x00, 0x00});   // push esi / mov esi, 3000h
    a.raw({0x8B, 0x0E});                    // again: mov ecx, [esi]
    a.raw({0x83, 0xC6, 0x04});              // add esi, 4
    a.raw({0x8B, 0x01});                    // mov eax, [ecx]
    const Va one = a.here();
    a.raw({0xFF, 0x50, 0x18});              // call [eax + 18h]
    a.raw({0x81, 0xFE, 0x0C, 0x30, 0x00, 0x00});   // cmp esi, 300Ch
    a.raw({0x72, 0xEE});                    // jb again
    a.raw({0x5E});                          // pop esi
    a.ret();
    CB_CHECK(calls(a).at(one).method);
});

CB_TEST("analyze.pointer_calls.what_holds_on_one_way_only_is_not_taken_for_the_object", [] {
    test::Asm a(kCode);
    a.raw({0x56, 0x8B, 0xF1});              // push esi / mov esi, ecx
    a.raw({0x85, 0xD2, 0x74, 0x04});        // test edx, edx / je on
    a.raw({0x8B, 0x74, 0x24, 0x08});        // mov esi, [esp + 8]
    a.raw({0x85, 0xF6});                    // on: test esi, esi
    a.raw({0x74, 0x04});                    // je out
    a.raw({0x8B, 0x06});                    // mov eax, [esi]
    const Va one = a.here();
    a.raw({0xFF, 0x10});                    // call [eax]
    a.raw({0x5E});                          // out: pop esi
    a.ret();
    CB_CHECK(!calls(a).at(one).object);
});

// KERNEL32's way into the drivers: what is behind it takes off what each call was given, one argument here and three there.
CB_TEST("analyze.pointer_calls.each_call_of_a_function_that_hands_on_has_its_own_count", [] {
    test::Asm a(kCode);
    a.raw({0x6A, 0x01});                    // push 1
    const Va one = a.here();
    a.raw({0xE8, 0x0D, 0, 0, 0});           // call gate
    a.raw({0x6A, 0x03, 0x6A, 0x02, 0x6A, 0x01});   // push 3 / push 2 / push 1
    const Va two = a.here();
    a.raw({0xE8, 0x02, 0, 0, 0});           // call gate
    a.ret();
    a.raw({0xCC});
    const Va gate = a.here();
    a.raw({0x8B, 0x44, 0x24, 0x04});        // gate: mov eax, [esp + 4]
    a.raw({0x8F, 0x04, 0x24});              // pop [esp]
    a.raw({0xFF, 0x1D, 0, 0x20, 0x40, 0});  // call far [402000h]
    a.raw({0xC2, 0x08, 0x00});              // ret 8
    const auto found = calls(a, nullptr, gate);
    CB_CHECK_EQ(found.at(one).bytes, 4);
    CB_CHECK_EQ(found.at(two).bytes, 12);
    CB_CHECK(!found.at(two).caller_removes && !found.at(two).object);
});

// KERNEL32's BFF74230 pops its argument before anything else and ends with a plain `ret`; QueueUserAPC calls it, and then the gate with four arguments.
CB_TEST("analyze.pointer_calls.a_function_that_pops_its_argument_first_has_taken_it_off", [] {
    test::Asm a(kCode);
    a.raw({0x56, 0x50, 0xE8, 0x18, 0, 0, 0});              // push esi / push eax / call enter
    a.raw({0x6A, 0x04, 0x6A, 0x03, 0x6A, 0x02, 0x6A, 0x01});   // push 4 / push 3 / push 2 / push 1
    const Va one = a.here();
    a.raw({0xE8, 0x11, 0, 0, 0});                          // call gate
    a.raw({0x5E, 0xC3}).pad_to(kCode + 0x1F);              // pop esi / ret
    const Va enter = a.here();
    a.raw({0x59, 0x5A, 0x51, 0xFF, 0x0A, 0xC3});           // enter: pop ecx / pop edx / push ecx / dec [edx] / ret
    const Va gate = a.here();
    a.raw({0x8B, 0x44, 0x24, 0x04});                       // gate: mov eax, [esp + 4]
    a.raw({0x8F, 0x04, 0x24});                             // pop [esp]
    a.raw({0xFF, 0x1D, 0, 0x20, 0x40, 0});                 // call far [402000h]
    a.raw({0xC2, 0x08, 0x00});                             // ret 8
    const auto found = calls(a, nullptr, enter, gate);
    CB_CHECK_EQ(found.at(one).bytes, 16);
    CB_CHECK(found.at(one).alone);
});

// KERNEL32's BFF766CC: two registers wait on the stack while the gate is called with three arguments, and are popped into the structure it filled.
CB_TEST("analyze.pointer_calls.what_is_popped_into_memory_after_a_call_is_no_argument_of_it", [] {
    test::Asm a(kCode);
    a.raw({0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x40});   // push ebp / mov ebp, esp / sub esp, 40h
    a.raw({0x50, 0x57, 0x8D, 0x7D, 0xC0});         // push eax / push edi / lea edi, [ebp - 40h]
    a.raw({0x57, 0x6A, 0x00, 0x6A, 0x14});         // push edi / push 0 / push 14h
    const Va one = a.here();
    a.raw({0xE8, 0x08, 0, 0, 0});                  // call gate
    a.raw({0x8F, 0x47, 0x1C, 0x8F, 0x47, 0x30});   // pop [edi + 1Ch] / pop [edi + 30h]
    a.raw({0xC9, 0xC3});                           // leave / ret
    const Va gate = a.here();
    a.raw({0x8B, 0x44, 0x24, 0x04});               // gate: mov eax, [esp + 4]
    a.raw({0x8F, 0x04, 0x24});                     // pop [esp]
    a.raw({0xFF, 0x1D, 0, 0x20, 0x40, 0});         // call far [402000h]
    a.raw({0xC2, 0x08, 0x00});                     // ret 8
    const auto found = calls(a, nullptr, gate);
    CB_CHECK_EQ(found.at(one).bytes, 12);
});

// The same with the service's number in the function itself (KERNEL32's BFF713E2).
CB_TEST("analyze.pointer_calls.a_function_that_has_the_services_number_hands_on_too", [] {
    test::Asm a(kCode);
    a.raw({0x6A, 0x03, 0x6A, 0x02, 0x6A, 0x01});   // push 3 / push 2 / push 1
    const Va one = a.here();
    a.raw({0xE8, 0x02, 0, 0, 0});           // call gate
    a.ret();
    a.raw({0xCC});
    const Va gate = a.here();
    a.raw({0xB8, 0x01, 0, 0x01, 0});        // gate: mov eax, 10001h
    a.raw({0x2E, 0xFF, 0x1D, 0, 0x20, 0x40, 0});   // call far cs:[402000h]
    a.ret();
    const auto found = calls(a, nullptr, gate);
    CB_CHECK_EQ(found.at(one).bytes, 12);
    CB_CHECK(!found.at(one).caller_removes);
});

// KERNEL32's BFF86EAE: `push edi` stands before a branch, and is an argument on both ways. What stands behind the handler of its `__try` is no function's, and is
// its end all the same: without it nothing said how many, and the driver was called with one argument less than it takes.
CB_TEST("analyze.pointer_calls.a_push_before_a_branch_is_an_argument_on_both_ways", [] {
    const auto of = [](bool tail) {
        test::Asm a(kCode);
        a.raw({0x55, 0x8B, 0xEC, 0x57});        // push ebp / mov ebp, esp / push edi
        a.raw({0x8D, 0x7D, 0x08});              // lea edi, [ebp + 8]
        a.raw({0x57});                          // push edi
        a.raw({0x75, 0x04});                    // jne other
        a.raw({0xFF, 0xD0});                    // call eax
        a.raw({0xEB, static_cast<std::uint8_t>(tail ? 0x0B : 0x06)});   // jmp end
        a.raw({0x6A, 0x02, 0x6A, 0x01});        // other: push 2 / push 1
        const Va two = a.here();
        a.raw({0xFF, 0xD1});                    // call ecx
        if (!tail) {
            a.raw({0x8B, 0xE5, 0x5D, 0xC3});    // end: mov esp, ebp / pop ebp / ret      (says nothing of the stack)
            return calls(a).at(two).bytes;
        }
        a.raw({0xEB, 0x03});                    // jmp end
        const Va handler = a.here();
        a.raw({0x33, 0xC0, 0xC3});              // (another function) xor eax, eax / ret
        a.raw({0x5F, 0x8B, 0xE5, 0x5D, 0xC3});  // end: pop edi / mov esp, ebp / pop ebp / ret
        return calls(a, nullptr, handler).at(two).bytes;
    };
    CB_CHECK_EQ(of(false), -1);
    CB_CHECK_EQ(of(true), 12);
});

// add(l->state(), 6, 5): the 5 and the 6 are pushed before `state` is called, and are for `add`.
CB_TEST("analyze.pointer_calls.what_the_function_after_it_needs_is_not_a_methods_argument", [] {
    test::Asm a(kCode);
    a.raw({0x6A, 0x05, 0x6A, 0x06});              // push 5 / push 6
    a.raw({0x8B, 0xCE});                          // mov ecx, esi
    const Va state = a.here();
    a.raw({0xFF, 0x12});                          // call [edx]
    a.raw({0x50});                                // push eax
    a.raw({0xE8, 0x04, 0x00, 0x00, 0x00});        // call add
    a.raw({0x83, 0xC4, 0x0C});                    // add esp, 12
    a.ret();
    const Va add = a.here();
    a.raw({0x8B, 0x44, 0x24, 0x04});              // add: mov eax, [esp + 4]
    a.raw({0x03, 0x44, 0x24, 0x08});              // add eax, [esp + 8]
    a.raw({0x03, 0x44, 0x24, 0x0C});              // add eax, [esp + 12]
    a.ret();
    const auto found = calls(a, nullptr, add);
    CB_CHECK_EQ(found.at(state).bytes, 0);
    CB_CHECK(found.at(state).object);
    CB_CHECK(!found.at(state).guessed);
});

// f(o->get(&t), 6, 5), in a function with a frame: `f` needs three, so `get` takes the one that is left.
CB_TEST("analyze.pointer_calls.what_the_function_after_it_leaves_is_the_methods", [] {
    test::Asm a(kCode);
    a.raw({0x55, 0x8B, 0xEC});                    // push ebp / mov ebp, esp
    a.raw({0x6A, 0x05, 0x6A, 0x06, 0x6A, 0x07});  // push 5 / push 6 / push 7
    a.raw({0x8B, 0xCE});                          // mov ecx, esi
    const Va get = a.here();
    a.raw({0xFF, 0x12});                          // call [edx]
    a.raw({0x50});                                // push eax
    a.raw({0xE8, 0x07, 0x00, 0x00, 0x00});        // call f
    a.raw({0x83, 0xC4, 0x0C});                    // add esp, 12
    a.raw({0x8B, 0xE5, 0x5D});                    // mov esp, ebp / pop ebp
    a.ret();
    const Va f = a.here();
    a.raw({0x8B, 0x44, 0x24, 0x04});              // f: mov eax, [esp + 4]
    a.raw({0x03, 0x44, 0x24, 0x08});              // add eax, [esp + 8]
    a.raw({0x03, 0x44, 0x24, 0x0C});              // add eax, [esp + 12]
    a.ret();
    const auto found = calls(a, nullptr, f);
    CB_CHECK_EQ(found.at(get).bytes, 4);
    CB_CHECK(!found.at(get).guessed);
});

// The same, and the end of `f` stands behind the handler of its `catch`, which is taken for a function.
CB_TEST("analyze.pointer_calls.a_function_whose_end_is_behind_its_handler_removes_what_that_end_does", [] {
    test::Asm a(kCode);
    a.raw({0x55, 0x8B, 0xEC});                    // push ebp / mov ebp, esp
    a.raw({0x6A, 0x05, 0x6A, 0x06, 0x6A, 0x07});  // push 5 / push 6 / push 7
    a.raw({0x8B, 0xCE});                          // mov ecx, esi
    const Va get = a.here();
    a.raw({0xFF, 0x12});                          // call [edx]
    a.raw({0x50});                                // push eax
    a.raw({0xE8, 0x04, 0x00, 0x00, 0x00});        // call f
    a.raw({0x8B, 0xE5, 0x5D});                    // mov esp, ebp / pop ebp
    a.ret();
    const Va f = a.here();
    a.raw({0x55, 0x8B, 0xEC});                    // f: push ebp / mov ebp, esp
    a.raw({0xEB, 0x06});                          // jmp L
    const Va handler = a.here();
    a.raw({0xB8, 0x00, 0x00, 0x00, 0x00});        // mov eax, 0
    a.ret();
    const Va end = a.here();
    a.raw({0xC9, 0xC2, 0x0C, 0x00});              // L: leave / ret 12
    for (const Va taken_for_one : {Va{0}, end}) {   // (WB32's 419491: the end is taken for a function as well)
        const auto found = calls(a, nullptr, f, handler, taken_for_one);
        CB_CHECK_EQ(found.at(get).bytes, 4);
        CB_CHECK(!found.at(get).guessed);
    }
});

}  // namespace pointer_calls_test
