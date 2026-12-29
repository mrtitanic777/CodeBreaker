// Tests of what is done to 16-bit instructions last: a form with other effects is taken only where nothing asks for them.
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "build/codegen16/shorter.hpp"
#include "build/codegen16/tidy.hpp"
#include "build/codegen16/ungiven.hpp"
#include "build/codegen16/webs.hpp"
#include "core/testing.hpp"

namespace cb::build::codegen16 {
namespace {

constexpr SymbolId kVariable = 7;

Ins ins(Mop op, Operand a = {}, Operand b = {}) {
    Ins made;
    made.op = op;
    made.a = a;
    made.b = b;
    return made;
}
Ins at(int label) {
    Ins made = ins(Mop::Label);
    made.label = label;
    return made;
}
Ins jump_if(Condition condition, int label) {
    Ins made = ins(Mop::JumpIf);
    made.condition = condition;
    made.label = label;
    return made;
}
Ins gives_back(RegSet gives) {
    Ins made = ins(Mop::Return);
    made.gives = gives;
    return made;
}
Operand variable() {
    Operand m;
    m.kind = Operand::Kind::Memory;
    m.symbol = kVariable;
    return m;
}
Operand through_bx() {
    Operand m;
    m.kind = Operand::Kind::Memory;
    m.base = BX;
    return m;
}
std::size_t count(const Body& body, Mop op) {
    std::size_t n = 0;
    for (const Ins& i : body.code) n += i.op == op ? 1 : 0;
    return n;
}

// Branches are joined where they end in the same instructions: whatever one of them says otherwise keeps them apart, but not where it came from.
CB_TEST("codegen16.instructions_are_the_same_only_when_all_they_say_is", [] {
    const auto code_of = [](std::vector<std::uint8_t> bytes, std::int32_t plus) {
        InlineCode code;
        code.bytes = std::move(bytes);
        code.fixups.push_back({.at = 0, .kind = Fixup::Kind::Offset, .symbol = kVariable, .plus = plus});
        return std::make_shared<const InlineCode>(std::move(code));
    };
    Ins one = ins(Mop::Call, variable());
    one.code = code_of({0xEC}, 0);
    using Change = void (*)(Ins&);
    for (const Change change : std::initializer_list<Change>{
             [](Ins& i) { i.op = Mop::X87; }, [](Ins& i) { i.size = 1; }, [](Ins& i) { i.a.value = 2; }, [](Ins& i) { i.b = in(AX); }, [](Ins& i) { i.c = in(AX); },
             [](Ins& i) { i.condition = Condition::Less; }, [](Ins& i) { i.label = 3; }, [](Ins& i) { i.targets = {1}; }, [](Ins& i) { i.symbol = kVariable; },
             [](Ins& i) { i.far_call = true; }, [](Ins& i) { i.push_cs = true; }, [](Ins& i) { i.whole = true; }, [](Ins& i) { i.counts_down = true; }, [](Ins& i) { i.gives = bit(AX); },
             [](Ins& i) { i.takes = bit(AX); }, [](Ins& i) { i.loses = bit(SI); }, [](Ins& i) { i.keeps_segment = true; }, [](Ins& i) { i.x87 = 0xDEC1; }, [](Ins& i) { i.emulated = true; },
             [](Ins& i) { i.library = Library::Strlen; }, [](Ins& i) { i.crosses = true; }, [](Ins& i) { i.pops = 4; }, [](Ins& i) { i.code = nullptr; }}) {
        Ins other = one;
        change(other);
        CB_CHECK(!same_instruction(one, other));
    }
    Ins other = one;
    other.code = code_of({0xEC}, 0);      // (the same bytes at another place)
    other.line = other.block = 7;
    other.at_entry = other.of_long = other.of_variable = true;
    CB_CHECK(same_instruction(one, other));
    other.code = code_of({0xEE}, 0);
    CB_CHECK(!same_instruction(one, other));
    other.code = code_of({0xEC}, 2);
    CB_CHECK(!same_instruction(one, other));
});

// `loop` leaves the flags as they were: not where something still asks for those of `dec cx`, be it behind a label.
CB_TEST("codegen16.a_loop_counts_down_with_loop_when_nothing_asks_for_the_flags", [] {
    const auto counts = [](bool asks) {
        Body body;
        body.labels = 3;
        body.code = {at(0), ins(Mop::Inc, in(DX)), ins(Mop::Dec, in(CX)), jump_if(Condition::NotEqual, 0), at(1)};
        if (asks) body.code.push_back(jump_if(Condition::Equal, 2));
        body.code.insert(body.code.end(), {ins(Mop::Mov, in(DX), immediate(9)), at(2), gives_back(bit(DX))});
        count_with_loop(body);
        return count(body, Mop::Dec) == 0;
    };
    CB_CHECK(counts(false));
    CB_CHECK(!counts(true));
});

// `cwd` leaves the flags as they are, and `xor dx,dx`, which stands for it when the number is moved away from it, does not.
CB_TEST("codegen16.a_number_stays_beside_its_cwd_when_the_flags_are_asked_for", [] {
    const auto widens = [](bool asks) {
        Body body;
        body.labels = 1;
        body.code = {ins(Mop::Mov, in(BX), variable()), ins(Mop::Sub, through_bx(), in(CX)), ins(Mop::Mov, in(AX), immediate(5)), ins(Mop::Cwd)};
        if (asks) body.code.insert(body.code.end(), {jump_if(Condition::Equal, 0), ins(Mop::Mov, in(AX), immediate(6)), at(0)});
        body.code.push_back(gives_back(bit(AX) | bit(DX)));
        Function f;
        finish(body, f, {});
        return count(body, Mop::Cwd) == 1;
    };
    CB_CHECK(!widens(false));
    CB_CHECK(widens(true));
});

// What AX was compared with says nothing of it behind a label that is reached in another way too.
CB_TEST("codegen16.a_comparison_does_not_hold_behind_a_label", [] {
    Body body;
    body.labels = 2;
    body.code = {ins(Mop::Cmp, in(DX), immediate(3)), jump_if(Condition::Equal, 0), ins(Mop::Cmp, in(AX), immediate(5)), at(0), jump_if(Condition::NotEqual, 1),
                 ins(Mop::Mov, in(AX), immediate(5)), at(1), gives_back(bit(AX))};
    tidy(body, {}, true, false);
    CB_CHECK_EQ(count(body, Mop::Mov), 1U);
});

// A switch's `mov bx,ax` is `xchg ax,bx` only when nothing needs AX behind the jump.
CB_TEST("codegen16.a_copy_becomes_an_exchange_when_its_source_is_done_with", [] {
    const auto exchanges = [](RegSet wanted) {
        Body body;
        Ins copy = ins(Mop::Mov, in(BX), in(AX));
        copy.exchanges = true;
        body.code = {copy, ins(Mop::Mov, in(CX), through_bx()), gives_back(wanted)};
        body.code.insert(body.code.begin() + 2, ins(Mop::Push, in(CX)));
        tidy(body, {}, true, false);
        return count(body, Mop::Xchg) == 1;
    };
    CB_CHECK(exchanges(0));
    CB_CHECK(!exchanges(bit(AX)));
});

// The 8086 has no push of a number.
CB_TEST("codegen16.a_number_is_pushed_through_a_register_on_the_8086", [] {
    const auto pushes_it = [](int processor) {
        Body body;
        body.code = {ins(Mop::Mov, in(AX), immediate(5)), ins(Mop::Push, in(AX)), ins(Mop::Call), gives_back(0)};
        shorten(body, {}, processor);
        return count(body, Mop::Mov) == 0;
    };
    CB_CHECK(!pushes_it(0));
    CB_CHECK(pushes_it(2));
});

// What is read from the frame has been put there: by one of the ways at least, for only the C can say which is taken.
CB_TEST("codegen16.a_local_that_nothing_was_put_into_is_found", [] {
    const auto place = [](int local) {
        Operand m;
        m.kind = Operand::Kind::Memory;
        m.local = local;
        return m;
    };
    const Ins store = ins(Mop::Mov, place(1), in(DX)), read = ins(Mop::Mov, in(AX), place(1)), returns = gives_back(bit(AX));
    const auto found = [](std::vector<Ins> code, std::vector<Local> locals = std::vector<Local>(2)) {
        Body body;
        body.labels = 2;
        body.code = std::move(code);
        return read_before_given(body, locals);
    };
    CB_CHECK(found({read, store, returns}) == 1);
    CB_CHECK(found({ins(Mop::Mov, place(0), in(DX)), read, returns}) == 1);
    CB_CHECK(!found({store, read, returns}));
    CB_CHECK(!found({jump_if(Condition::Equal, 0), store, at(0), read, returns}));
    // round a loop it has been given
    CB_CHECK(!found({ins(Mop::Mov, in(CX), immediate(3)), at(0), jump_if(Condition::Equal, 1), read, at(1), store, ins(Mop::Dec, in(CX)), jump_if(Condition::NotEqual, 0), returns}));
    // the C itself reads it so; its address is used; it has another one's place
    std::vector<Local> locals(2);
    locals[1].is_given = true;
    CB_CHECK(found({read, returns}, locals) == 1);   // (only the generator's own steps made it so)
    locals[1].may_be_ungiven = true;
    CB_CHECK(!found({read, returns}, locals));
    CB_CHECK(!found({ins(Mop::Lea, in(BX), place(1)), read, returns}));
    locals[1].is_given = false;
    locals[1].home = 0;
    CB_CHECK(!found({ins(Mop::Mov, place(0), in(DX)), read, returns}, locals));
});

// What the C reads without having given it a value is told before anything is moved in it.
CB_TEST("codegen16.what_the_c_itself_reads_ungiven_is_noted", [] {
    Function f;
    f.locals.resize(5);
    const auto local = [&](int n) {
        Node* address = f.make(Op::LocalAddress, Type::U16);
        address->local = n;
        return address;
    };
    const auto read = [&](int n) {
        Node* load = f.make(Op::Load, Type::I16);
        load->a = local(n);
        return load;
    };
    const auto assigned = [&](int n, Node* value) {
        Node* assign = f.make(Op::Assign, Type::I16);
        assign->a = local(n);
        assign->b = value;
        return assign;
    };
    const auto give = [&](int n, Node* value) {
        Step step;
        step.kind = Step::Kind::Evaluate;
        step.value = assigned(n, value);
        f.body.push_back(step);
    };
    // locals by number: v0 = 5; v1 = v0; v1 = v2; v1 = (v3 = 5); v1 = v3; v1 = v0 && (v4 = 5); v1 = v4
    give(0, f.constant(Type::I16, 5));
    give(1, read(0));
    give(1, read(2));
    give(1, assigned(3, f.constant(Type::I16, 5)));
    give(1, read(3));
    Node* both = f.make(Op::AndAnd, Type::I16);
    both->a = read(0);
    both->b = assigned(4, f.constant(Type::I16, 5));
    give(1, both);
    give(1, read(4));
    note_ungiven(f);
    CB_CHECK(!f.locals[0].may_be_ungiven);
    CB_CHECK(!f.locals[1].may_be_ungiven);
    CB_CHECK(f.locals[2].may_be_ungiven);
    CB_CHECK(!f.locals[3].may_be_ungiven);
    CB_CHECK(f.locals[4].may_be_ungiven);
    CB_CHECK_EQ(f.body.size(), 7U);
});

}  // namespace
}  // namespace cb::build::codegen16
