// The complete 32-bit generator (build/codegen32/whole.hpp), given a tree by hand.
#include <stdexcept>
#include <string>

#include "build/codegen32/whole.hpp"
#include "core/testing.hpp"

namespace cb::build::codegen32::whole {
namespace {

bool holds(const MachineCode& code, std::size_t at, std::initializer_list<int> bytes) {
    std::string s;
    for (const int b : bytes) s += static_cast<char>(b);
    return at <= code.bytes.size() && std::string(code.bytes.begin(), code.bytes.end()).compare(at, s.size(), s) == 0;
}
Step step(Step::Kind kind, int label = -1, Node* value = nullptr) {
    Step s;
    s.kind = kind;
    s.label = label;
    s.value = value;
    return s;
}
Node* numbered(Function& f, Op op, int value, int size = 4) {
    Node* n = f.make(op, Type::Void);
    n->value = value;
    n->size = size;
    return n;
}
// *local = value
Node* put(Function& f, int local, int value) {
    Node* to = f.make(Op::LocalAddress, Type::U32);
    to->local = local;
    return f.make(Op::Assign, Type::I32, to, f.constant(Type::I32, value));
}

}  // namespace

// { T t; try { } catch (...) { r = 5; } }: the frame, the states, a cleanup and a handler as Visual C++ 2.0 has them with /GX /Od
CB_TEST("codegen32.a_frame_of_cpp_has_states_a_cleanup_and_a_handler", [] {
    Function f;
    f.cpp_frame = f.cpp_catches = true;
    f.self = 1;
    f.cpp_table = 2;
    f.routine = [](const char* name) -> SymbolId { return std::string(name) == "__CxxFrameHandler" ? 3 : 4; };
    f.locals.resize(1);
    f.labels = 1;
    f.body.push_back(step(Step::Kind::Evaluate, -1, numbered(f, Op::State, 0)));
    f.body.push_back(step(Step::Kind::Evaluate, -1, numbered(f, Op::State, 1, 1)));
    f.body.push_back(step(Step::Kind::Label, 0));
    f.body.push_back(step(Step::Kind::Evaluate, -1, numbered(f, Op::State, -1)));
    f.body.push_back(step(Step::Kind::Evaluate, -1, numbered(f, Op::RunCleanup, 0)));
    f.body.push_back(step(Step::Kind::Return));
    f.body.push_back(step(Step::Kind::Catch, 0));
    f.body.push_back(step(Step::Kind::Evaluate, -1, put(f, 0, 5)));
    f.body.push_back(step(Step::Kind::EndCatch, 0));
    f.body.push_back(step(Step::Kind::Cleanup, 0));
    f.body.push_back(step(Step::Kind::Evaluate, -1, put(f, 0, 6)));
    f.body.push_back(step(Step::Kind::EndCleanup));
    const Result r = generate(f);
    // push ebp / mov ebp,esp / push -1 / push handler
    CB_CHECK(holds(r.code, 0, {0x55, 0x8B, 0xEC, 0x6A, 0xFF, 0x68}));
    // mov [ebp-16],esp ends the prologue
    CB_CHECK(holds(r.code, r.body - 3, {0x89, 0x65, 0xF0}));
    CB_CHECK(holds(r.code, r.body, {0xC7, 0x45, 0xFC, 0, 0, 0, 0, 0xC6, 0x45, 0xFC, 1, 0xC7, 0x45, 0xFC, 0xFF, 0xFF, 0xFF, 0xFF, 0xE8}));
    CB_CHECK_EQ(r.places.at(0), -20);
    CB_CHECK_EQ(r.catches.size(), 1U);
    CB_CHECK_EQ(r.cleanups.size(), 1U);
    // mov dword ptr [ebp-20],5 / mov eax,offset the label / ret
    CB_CHECK(holds(r.code, r.catches.at(0), {0xC7, 0x45, 0xEC, 5, 0, 0, 0, 0xB8}));
    CB_CHECK(holds(r.code, r.catches.at(0) + 12, {0xC3}));
    CB_CHECK(holds(r.code, r.cleanups.at(0), {0xC7, 0x45, 0xEC, 6, 0, 0, 0, 0xC3}));
    bool goes_on = false, table = false, library = false;
    for (const codegen16::Fixup& x : r.code.fixups) {
        goes_on = goes_on || (x.at == r.catches.at(0) + 8 && x.symbol == 1 && x.plus == static_cast<std::int32_t>(r.body) + 11);
        table = table || x.symbol == 2;
        library = library || (x.symbol == 3 && x.kind == codegen16::Fixup::Kind::NearCall);
    }
    CB_CHECK(goes_on);
    CB_CHECK(table);
    CB_CHECK(library);
});

// The function goes on after a handler with the ESP kept in its frame: it must be the one below the room _alloca gave.
CB_TEST("codegen32.the_stack_after_alloca_is_kept_for_a_handler", [] {
    const auto made = [](bool in_handler) {
        Function f;
        f.cpp_frame = f.cpp_catches = true;
        f.self = 1;
        f.cpp_table = 2;
        f.routine = [](const char*) -> SymbolId { return 3; };
        f.labels = 1;
        const Step room = step(Step::Kind::Evaluate, -1, f.make(Op::Alloca, Type::U32, f.constant(Type::I32, 16)));
        if (!in_handler) f.body.push_back(room);
        f.body.push_back(step(Step::Kind::Label, 0));
        f.body.push_back(step(Step::Kind::Return));
        f.body.push_back(step(Step::Kind::Catch, 0));
        if (in_handler) f.body.push_back(room);
        f.body.push_back(step(Step::Kind::EndCatch, 0));
        return generate(f);
    };
    const Result r = made(false);
    bool kept = false;      // mov [ebp-16],esp behind the prologue
    for (std::size_t at = r.body; at < r.catches.at(0); ++at) kept = kept || holds(r.code, at, {0x89, 0x65, 0xF0});
    CB_CHECK(kept);
    bool refused = false;
    try { made(true); } catch (const std::logic_error&) { refused = true; }
    CB_CHECK(refused);
});

// __asm: a place in the frame and a jump take 1 byte where that is enough, and only the registers it writes are saved.
CB_TEST("codegen32.code_in_its_place_is_as_short_as_it_can_be", [] {
    const auto made = [](int size) {
        InPlaceCode code;
        // mov ebx,[near] / mov ebx,[far] / jnz 0 / mov ax,seg s / loop 0
        code.bytes = {0x8B, 0x9D, 0, 0, 0, 0, 0x8B, 0x9D, 0, 0, 0, 0, 0x0F, 0x85, 0, 0, 0, 0, 0x66, 0xB8, 0, 0, 0xE2, 0};
        for (int i = 0; i < 2; ++i) {
            InPlaceCode::Patch& p = code.patches.emplace_back();
            p.at = 2 + 6 * static_cast<std::size_t>(i);
            p.local = i;
            p.modrm = 1;
        }
        InPlaceCode::Patch& jump = code.patches.emplace_back();
        jump.at = 14;
        jump.label = 0;
        jump.shortens = true;
        InPlaceCode::Patch& segment = code.patches.emplace_back();
        segment.at = 20;
        segment.symbol = 1;
        segment.section = true;
        InPlaceCode::Patch& loop = code.patches.emplace_back();
        loop.at = 23;
        loop.label = 0;
        loop.size = 1;
        code.writes = 1U << EBX;
        Function f;
        f.optimize = true;
        f.labels = 1;
        f.locals.resize(2);
        f.locals[0].size = 8;
        f.locals[1].size = size;
        f.body.push_back(step(Step::Kind::Label, 0));
        Node* n = f.make(Op::InPlace, Type::Void);
        n->code = &code;
        f.body.push_back(step(Step::Kind::Evaluate, -1, n));
        return generate(f);
    };
    const Result r = made(400);
    // push ebp / mov ebp,esp / sub esp,408 / push ebx
    CB_CHECK(holds(r.code, 0, {0x55, 0x8B, 0xEC, 0x81, 0xEC, 0x98, 1, 0, 0, 0x53}));
    CB_CHECK(holds(r.code, r.body, {0x8B, 0x5D, 0xF8, 0x8B, 0x9D, 0x68, 0xFE, 0xFF, 0xFF, 0x75, 0xF5, 0x66, 0xB8, 0, 0, 0xE2, 0xEF, 0x5B, 0xC9, 0xC3}));
    CB_CHECK_EQ(r.code.fixups.size(), 1U);
    CB_CHECK(r.code.fixups.at(0).kind == codegen16::Fixup::Kind::Segment);
    CB_CHECK(holds(made(4).code, 6, {0x53, 0x8B, 0x5D, 0xF8, 0x8B, 0x5D, 0xF4}));
});

// The C of a stub, `{ import(); }`, for a rebuilt module: a jump, so that the import finds what the stub's caller gave. Microsoft's compiler makes a call.
CB_TEST("codegen32.the_last_call_of_a_stub_is_a_jump_when_the_shortest_code_is_asked_for", [] {
    const auto made = [](bool shortest, bool takes) {
        Function f;
        f.optimize = f.favour_size = true;
        f.gives_registers = f.shortest = shortest;
        Node* to = f.make(Op::GlobalAddress, Type::U32);
        to->symbol = 7;
        Node* n = f.make(Op::Call, Type::Void, to);
        n->callee_pops = true;
        if (takes) n->arguments.push_back(f.constant(Type::I32, 1));
        f.body.push_back(step(Step::Kind::Evaluate, -1, n));
        return generate(f).code;
    };
    const MachineCode stub = made(true, false);
    CB_CHECK(holds(stub, 0, {0xE9}));
    CB_CHECK_EQ(stub.fixups.size(), 1u);
    CB_CHECK_EQ(stub.fixups.at(0).at, 1u);
    CB_CHECK(holds(made(false, false), 0, {0xE8, 0, 0, 0, 0, 0xC3}));
    CB_CHECK(holds(made(true, true), 0, {0x6A, 0x01, 0xE8, 0, 0, 0, 0, 0xC3}));      // (the argument is on the stack: it stays a call)
});

// f(T(1), 5): the object is made where f finds it, and its address there is what the constructor is given.
CB_TEST("codegen32.an_argument_is_made_in_its_place", [] {
    enum class With { Nothing, Alloca, Convention };
    const auto made = [](bool optimize, With what) {
        Function f;
        f.optimize = f.gives_registers = optimize;
        f.locals.resize(1);
        const auto place = [&] {
            Node* n = f.make(Op::LocalAddress, Type::U32);
            n->local = 0;
            return n;
        };
        const auto called = [&](SymbolId symbol) {
            Node* to = f.make(Op::GlobalAddress, Type::U32);
            to->symbol = symbol;
            return f.make(Op::Call, Type::Void, to);
        };
        Node* constructor = called(7);
        constructor->this_in_ecx = constructor->callee_pops = true;
        constructor->arguments = {f.make(Op::Load, Type::U32, place()), f.constant(Type::I32, 1)};
        if (what == With::Alloca) constructor->arguments[1] = f.make(Op::Alloca, Type::U32, f.constant(Type::U32, 8));
        Node* argument = f.make(Op::MakeArgument, Type::Record, place(), constructor);
        argument->size = 7;
        Node* n = called(8);
        n->arguments = {argument, f.constant(Type::I32, 5)};
        const Passing own;
        if (what == With::Convention) n->passing = &own;
        f.routine = [](const char*) { return SymbolId{9}; };
        f.body.push_back(step(Step::Kind::Evaluate, -1, n));
        const MachineCode code = generate(f).code;
        return std::string(code.bytes.begin(), code.bytes.end());
    };
    // push 5; sub esp,8; mov [ebp-4],esp
    CB_CHECK(made(false, With::Nothing).find("\x6A\x05\x83\xEC\x08\x89\x65\xFC") != std::string::npos);
    // push 5; sub esp,8; mov ecx,esp; push 1
    CB_CHECK(made(true, With::Nothing).find("\x6A\x05\x83\xEC\x08\x8B\xCC\x6A\x01\xE8") != std::string::npos);
    CB_CHECK_THROWS_AS(std::logic_error, made(false, With::Alloca));
    CB_CHECK_THROWS_AS(std::logic_error, made(false, With::Convention));
});

}  // namespace cb::build::codegen32::whole
