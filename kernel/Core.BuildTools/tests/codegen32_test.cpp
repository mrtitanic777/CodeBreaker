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

}  // namespace cb::build::codegen32::whole
