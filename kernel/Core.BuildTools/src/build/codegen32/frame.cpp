#include "build/codegen32/frame.hpp"

#include <algorithm>
#include <bit>
#include <array>
#include <stdexcept>
#include <utility>

#include "build/codegen32/lower.hpp"

namespace cb::build::codegen32 {

namespace {

constexpr std::array<Reg, 4> kKept{EBX, ESI, EDI, EBP};

template <class F>
void each_slot(Unit& u, F&& f) {
    for (Ins& i : u.code)
        for (Operand* o : {&i.a, &i.b, &i.c})
            if (o->is_memory() && o->local >= 0) f(*o, u.slots[static_cast<std::size_t>(o->local)]);
}

// Those that have room, in the order they get it.
std::vector<std::size_t> in_order(Unit& u) {
    std::vector<bool> used(u.slots.size(), false);
    each_slot(u, [&](Operand& o, Slot&) { used[static_cast<std::size_t>(o.local)] = true; });
    std::vector<std::size_t> order;      // from the lowest up
    for (std::size_t i = u.slots.size(); i-- > 0;)
        if (!u.slots[i].parameter && !u.slots[i].is_fixed && (used[i] || u.slots[i].stays)) order.push_back(i);
    if (u.shortest) {      // the small ones, and of these the most used, are nearest to ESP, or to the EBP that is kept
        std::vector<int> times(u.slots.size(), 0);
        each_slot(u, [&](Operand& o, Slot&) { ++times[static_cast<std::size_t>(o.local)]; });
        std::ranges::stable_sort(order, {}, [&](std::size_t i) { return std::pair{u.slots[i].size, -times[i]}; });
    }
    return order;
}

int lay_out(Unit& u) {
    int size = 0;
    for (const std::size_t i : in_order(u)) {
        Slot& s = u.slots[i];
        s.has_room = true;
        s.offset = size;
        size += (s.size + 3) & ~3;
    }
    return size;
}

void add_base(Operand& o, Reg base) {
    if (o.base != kNoReg && o.index != kNoReg) throw std::logic_error("an address of three registers");
    if (o.base == kNoReg) o.base = base;
    else if (o.scale == 1) {
        o.index = o.base;
        o.base = base;
    }
}

// For size EBP is worth its instructions when what is on the stack is named more than three times: [ebp+n] is a byte shorter. Parameters that are only loaded
// or used as operands do not count.
bool wants_frame(const Unit& u) {
    if (!u.favour_size) return false;
    int named = 0;
    for (const Ins& i : u.code)
        for (const Operand* o : {&i.a, &i.b, &i.c})
            if (o->is_memory() && o->local >= 0) named += !u.slots[static_cast<std::size_t>(o->local)].parameter || i.op == Mop::Push || i.op == Mop::Lea;
    return named > 3;
}
constexpr int kPage = 4096;

// A frame that is asked for is made when something on the stack is named.
bool uses_stack(Unit& u) {
    bool is_named = false;
    each_slot(u, [&](Operand&, Slot&) { is_named = true; });
    return is_named;
}
bool begins_frame(const Ins& i) { return i.op == Mop::Mov && i.a.is_register() && i.a.reg == EBP && i.b.is_register() && i.b.reg == ESP; }
bool ends_frame(const Ins& i) { return i.op == Mop::Mov && i.a.is_register() && i.a.reg == ESP; }

}  // namespace

bool is_over_a_page(Unit& u) { return lay_out(u) >= kPage; }

void add_entry_and_exit(Unit& u) {
    const int room = lay_out(u);
    RegSet written = 0;
    for (const Ins& i : u.code)
        for (const Reg r : effects_of(i).writes) written |= bit(r);
    u.framed = u.asks_frame ? uses_stack(u) || std::ranges::any_of(u.code, &Ins::pops_unknown) : (written & bit(EBP)) == 0 && wants_frame(u);
    for (const Reg r : kKept) u.saved |= static_cast<RegSet>(written & bit(r));
    std::vector<Ins> code;
    const auto put = [&](Mop op, Operand a, Operand b = {}) {
        Ins i;
        i.op = op;
        i.a = a;
        i.b = b;
        code.push_back(i);
    };
    u.entry = room;
    const auto tell = [&](std::size_t from, Ins::Told::Way way) {
        for (std::size_t i = from; i < code.size(); ++i) code[i].told.way = way;
    };
    if (u.framed) {
        u.entry += 4;
        put(Mop::Push, in(EBP));
        put(Mop::Mov, in(EBP), in(ESP));
    }
    if (room >= kPage && u.check_stack == 0) throw NotYet("a frame of more than a page");
    if (room >= kPage) {
        put(Mop::Mov, in(EAX), number(room));
        put(Mop::Call, {});
        code.back().symbol = u.check_stack;
        code.back().takes = bit(EAX);
        code.back().pops = -room;
    } else if (room != 0) put(Mop::Sub, in(ESP), number(room));
    for (const Reg r : kKept)
        if (written & bit(r)) {
            put(Mop::Push, in(r));
            u.entry += 4;
        }
    tell(0, Ins::Told::Way::In);
    for (const Ins& i : u.code) {
        const std::size_t before = code.size();
        if (i.op == Mop::Return) {
            for (std::size_t k = kKept.size(); k-- > 0;)
                if (written & bit(kKept[k])) put(Mop::Pop, in(kKept[k]));
            if (room != 0 && u.framed) put(Mop::Mov, in(ESP), in(EBP));
            else if (room != 0) put(Mop::Add, in(ESP), number(room));
            if (u.framed) put(Mop::Pop, in(EBP));
        }
        code.push_back(i);
        if (i.op == Mop::Return) {
            tell(before, Ins::Told::Way::Out);
            tell_line(code, before, i.told.line);
        }
    }
    u.code = std::move(code);
}

int place_from_ebp(Unit& u, int above) {
    for (const std::size_t i : in_order(u)) {
        Slot& s = u.slots[i];
        s.has_room = true;
        above += (s.size + 3) & ~3;
        s.offset = -above;
    }
    each_slot(u, [](Operand& o, Slot& s) {
        o.value += s.parameter ? 8 + s.offset : s.offset;
        o.local = -1;
        add_base(o, EBP);
    });
    return above;
}

std::vector<codegen16::MachineCode::Home> homes_of(Unit& u, std::size_t count) {
    using Home = codegen16::MachineCode::Home;
    const auto of_slot = [&](std::size_t i) -> Home {
        const Slot& s = u.slots[i];
        if ((!s.parameter && !s.has_room && !s.is_fixed)) return {};
        return {Home::Kind::Frame, s.parameter ? (u.framed ? 8 : 4) + s.offset : s.offset - u.room};
    };
    std::vector<Home> homes(count);
    std::vector<bool> is_known(count, false);
    for (const Unit::Kept& k : u.kept) {
        const auto v = static_cast<std::size_t>(k.variable);
        if (v >= count) continue;
        Home now;
        if (k.reg != kNoReg) now = {Home::Kind::Register, static_cast<std::int32_t>(k.reg)};
        else if (k.slot >= 0) now = of_slot(static_cast<std::size_t>(k.slot));
        homes[v] = is_known[v] && homes[v] != now ? Home{} : now;      // (in several places: none is told)
        is_known[v] = true;
    }
    for (std::size_t v = 0; v < count; ++v)
        if (!is_known[v]) homes[v] = of_slot(v);
    return homes;
}

std::optional<codegen16::MachineCode::NoFrame> no_frame_of(const Unit& u) {
    if (u.framed) return std::nullopt;
    codegen16::MachineCode::NoFrame stack;
    stack.room = u.room;
    for (const Slot& s : u.slots)
        if (s.parameter) stack.parameters = std::max(stack.parameters, s.offset + ((s.size + 3) & ~3));
    stack.saved = std::popcount(static_cast<unsigned>(u.saved));
    stack.saves_ebp = (u.saved & bit(EBP)) != 0;
    return stack;
}

void place_operands(Unit& u) {
    const int room = lay_out(u);       // from EBP down to the lowest variable
    u.room = room;
    std::vector<int> at_label(static_cast<std::size_t>(u.labels), -1);
    int depth = 0;      // the bytes between ESP and the return address
    bool known = true, framed = false;
    std::vector<std::pair<std::size_t, int>> lost;      // behind which instruction ESP is set again, and the depth there
    const auto reach = [&](int label) {
        int& there = at_label[static_cast<std::size_t>(label)];
        if (there >= 0 && there != depth) throw std::logic_error("two depths of the stack at one place");
        there = depth;
    };
    for (Ins& i : u.code) {
        if (i.op == Mop::Label) {
            if (known) reach(i.label);
            else if (at_label[static_cast<std::size_t>(i.label)] >= 0) depth = at_label[static_cast<std::size_t>(i.label)];
            else depth = u.entry;      // (only reached from below: a loop's, between statements)
            if (!known) framed = u.framed;
            known = true;
        }
        for (Operand* o : {&i.a, &i.b, &i.c}) {
            if (!o->is_memory() || o->local < 0) continue;
            const Slot& s = u.slots[static_cast<std::size_t>(o->local)];
            const std::int32_t from_ebp = o->value + (s.parameter ? 8 + s.offset : s.offset - room), from_esp = o->value + depth - room - 4 + s.offset;
            const auto is_near = [](std::int32_t v) { return v >= -128 && v <= 127; };
            const bool by_esp = u.shortest && framed && !s.parameter && !is_near(from_ebp) && is_near(from_esp) && (o->index == kNoReg || o->scale == 1 || o->base == kNoReg);
            const Reg base = framed && !by_esp ? EBP : ESP;
            if (by_esp) o->value = from_esp;
            else if (framed) o->value += s.parameter ? 8 + s.offset : s.offset - room;
            else o->value += s.parameter ? depth + 4 + s.offset : depth - room - (u.framed ? 4 : 0) + s.offset;
            o->local = -1;
            add_base(*o, base);
        }
        if (begins_frame(i)) framed = true;
        if (ends_frame(i)) depth = 4;
        if (i.op == Mop::Pop && i.a.reg == EBP && u.framed) framed = false;
        switch (i.op) {
        case Mop::Push: depth += 4; break;
        case Mop::Pop: depth -= 4; break;
        case Mop::Call: case Mop::CallThrough:
            depth -= i.pops;
            if (i.pops_unknown) lost.emplace_back(static_cast<std::size_t>(&i - u.code.data()), depth);
            break;
        case Mop::Add: if (i.a.is_register() && i.a.reg == ESP) depth -= i.b.value; break;
        case Mop::Sub: if (i.a.is_register() && i.a.reg == ESP) depth += i.b.value; break;
        case Mop::Jump: reach(i.label); known = false; break;
        case Mop::JumpIf: reach(i.label); break;
        case Mop::JumpTable:
            for (const int t : i.targets) reach(t);
            known = false;
            break;
        case Mop::Return: known = false; break;
        default: break;
        }
    }
    set_stack(u.code, lost);
}

void set_stack(std::vector<Ins>& code, const std::vector<std::pair<std::size_t, int>>& lost) {
    for (std::size_t n = lost.size(); n-- > 0;) {
        auto [at, depth] = lost[n];
        const auto next = code.begin() + static_cast<std::ptrdiff_t>(at) + 1;
        Ins set;
        set.op = Mop::Lea;
        set.a = in(ESP);
        set.told = code[at].told;
        const bool takes_off = next != code.end() && next->op == Mop::Add && next->a.is_register() && next->a.reg == ESP && next->b.is_number();
        if (takes_off) depth -= next->b.value;
        set.b.kind = Operand::Kind::Memory;
        set.b.base = EBP;
        set.b.value = 4 - depth;
        if (depth == 4) {
            set.op = Mop::Mov;
            set.b = in(EBP);
        }
        if (takes_off) *next = std::move(set);
        else code.insert(next, std::move(set));
    }
}

}  // namespace cb::build::codegen32
