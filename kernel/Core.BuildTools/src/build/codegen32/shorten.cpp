#include "build/codegen32/shorten.hpp"

#include <algorithm>
#include <array>
#include <map>
#include <set>
#include <utility>

#include "build/codegen32/colour.hpp"
#include "build/codegen32/flow.hpp"
#include "build/codegen32/fold.hpp"
#include "build/codegen32/for_speed.hpp"
#include "build/codegen32/frame.hpp"
#include "build/codegen32/layout.hpp"
#include "build/codegen32/lower.hpp"
#include "build/codegen32/schedule.hpp"
#include "build/codegen32/take_turns.hpp"
#include "build/codegen32/tidy.hpp"

namespace cb::build::codegen32 {

namespace {

constexpr std::array<Reg, 4> kHolding{EAX, ECX, EDX, EBX};
constexpr std::array<Reg, 2> kCopying{ESI, EDI};

bool is_call(const Ins& i) { return i.op == Mop::Call || i.op == Mop::CallThrough; }

// The code with values in place of registers, but where an instruction asks for one by its number.
class Freed {
public:
    explicit Freed(FramedCode& made) : made_(made) {}

    // An instruction whose registers are not known.
    bool has_unknown() const {
        return std::ranges::any_of(made_.code, [](const Ins& i) {
            return (i.op == Mop::Raw && i.changes == 0) || i.op == Mop::CallLabel || i.op == Mop::MakeFrame || i.op == Mop::DropFrame || i.op == Mop::Return
                   || (i.a.is_register() && i.a.reg == EBP) || (i.b.is_register() && i.b.reg == EBP);
        });
    }

    Unit run() {
        name_places();
        find_parts();
        do {
            u_ = {};
            make();
        } while (has_more_reached());
        return std::move(u_);
    }

private:
    void make() {
        is_split_.clear();
        u_.labels = made_.labels;
        u_.favour_size = made_.favour_size;
        u_.shortest = made_.shortest;
        u_.asks_frame = made_.asks_frame;
        u_.keeps_frame = made_.keeps_frame;
        u_.loads_may_fault = made_.loads_may_fault;
        u_.ways_in = made_.ways_in;
        for (const FramedCode::Place& p : made_.places)
            u_.slots.push_back({.size = p.size, .parameter = p.parameter, .offset = p.parameter ? p.at - 8 : p.is_fixed ? p.at : 0, .is_array = p.is_fixed, .is_fixed = p.is_fixed});
        choose_parts();
        for (Reg& r : now_) r = u_.make();
        has_assembly_ = std::ranges::any_of(made_.code, &Ins::is_assembly);
        for (Reg& r : copying_) r = has_assembly_ ? u_.make() : kNoReg;
        if (has_assembly_)
            for (const Reg r : {EAX, ECX, EDX}) copy(now_[r], r);     // (assembly may begin with what arrives there)
        entry();
        for (const Ins& i : made_.code) instruction(i);
        std::vector<LeftValue> left;
        for (const auto& [part, k] : parts_)
            if (const LeftOver& l = made_.places[static_cast<std::size_t>(part.first)].left_over; l.reg >= 0 && k.never_set) left.push_back({k.value, l});
        take_left_over(u_, left);
        for (const Reg r : kHolding)
            if (made_.result & bit(r)) copy(r, now_[r]);
        Ins end;
        end.op = Mop::Return;
        end.pops = made_.pops;
        end.takes = made_.result;
        u_.code.push_back(end);
        // (several values: nowhere)
        for (const int p : is_split_) u_.kept.push_back({.variable = p});
    }

    using Part = std::pair<int, int>;       // a place, and which four bytes of it
    struct Known {
        int written = 0, read = 0;          // the most bytes at once
        bool whole = true;                  // always from its first byte, and written in one size
        Reg value = kNoReg;
        bool never_set = false;
        std::set<int> parts;                // of the function: where it is named
        bool reached = false;               // from outside, or by more than one of them
        bool again = false;                 // ... but never changed: loaded again at each way in
    };

    // [EBP+n] becomes a place and what is added to where it begins.
    void name_places() {
        for (Ins& i : made_.code)
            for (Operand* o : {&i.a, &i.b, &i.c}) {
                if (!o->is_memory()) continue;
                if (o->base != EBP) {
                    o->local = -1;
                    continue;
                }
                if (o->local < 0) o->local = place_at(o->value);
                o->value -= made_.places[static_cast<std::size_t>(o->local)].at;
                o->base = kNoReg;
            }
    }
    int place_at(int at) const {
        for (std::size_t p = 0; p < made_.places.size(); ++p)
            if (at >= made_.places[p].at && at < made_.places[p].at + made_.places[p].size) return static_cast<int>(p);
        throw NotYet("a place of the frame that nothing has");
    }

    void find_parts() {
        named_in_.resize(made_.places.size());
        has_address_.resize(made_.places.size());
        for (const Ins& i : made_.code)
            for (const Operand* o : {&i.a, &i.b, &i.c}) {
                if (!o->is_memory() || o->local < 0) continue;
                named_in_[static_cast<std::size_t>(o->local)].insert(i.part);
                if (i.op == Mop::Lea || o->index != kNoReg || o->symbol != 0 || i.op == Mop::Raw || i.op == Mop::Float) {
                    has_address_[static_cast<std::size_t>(o->local)] = true;
                    continue;
                }
                const int size = i.op == Mop::Push || i.op == Mop::CallThrough ? 4 : i.size, first = o->value & 3;
                Known& k = parts_[{o->local, o->value - first}];
                k.parts.insert(i.part);
                if (first != 0) k.whole = false;
                if (first + size > 4) parts_[{o->local, o->value - first + 4}].whole = false;
                if (o == &i.a && writes_first(i)) {
                    if (k.written != 0 && k.written != size) k.whole = false;
                    k.written = size;
                } else k.read = std::max(k.read, size);
            }
        for (auto& [part, k] : parts_) k.reached = k.parts.size() > 1;
    }

    // Four bytes that are only read and written, and never by an address, are a value: unless they are reached from outside.
    void choose_parts() {
        const auto is_handlers = [&](int part) { return part > 0 && made_.is_handler[static_cast<std::size_t>(part)]; };
        for (std::size_t p = 0; p < made_.places.size(); ++p) {
            u_.slots[p].is_array = u_.slots[p].is_array || has_address_[p] || made_.places[p].is_volatile;
            u_.slots[p].stays = made_.places[p].may_be_caught && std::ranges::all_of(named_in_[p], is_handlers);
        }
        for (auto& [part, k] : parts_) {
            const auto place = static_cast<std::size_t>(part.first);
            k.value = kNoReg;
            k.again = k.reached && k.written == 0 && (u_.slots[place].parameter || made_.places[place].passed != kNoReg) && !has_address_[place];
            if (!k.whole || u_.slots[place].is_array || u_.slots[place].stays || (k.reached && !k.again) || (k.written != 0 && k.read > k.written)) continue;
            k.value = u_.make({.local = u_.slots[place].parameter ? part.first : -1});
            if (made_.places[place].size > 4) is_split_.insert(part.first);
            else if (k.written != 0 || !u_.slots[place].parameter) u_.value(k.value).variable = part.first;
            k.never_set = k.written == 0 && !u_.slots[place].parameter && made_.places[place].passed == kNoReg;
        }
        // (a call may run one of the parts, which changes what is in memory)
        if (!made_.ways_in.empty())
            for (std::size_t p = 0; p < made_.places.size(); ++p) u_.slots[p].is_array = u_.slots[p].is_array || !u_.slots[p].parameter || is_changed(static_cast<int>(p));
    }
    bool is_changed(int place) const {
        return std::ranges::any_of(parts_, [&](const auto& p) { return p.first.first == place && p.second.written != 0; });
    }
    // Whether a value is wanted where no register is as it was.
    bool has_more_reached() {
        if (made_.ways_in.empty()) return false;
        bool more = false;
        const std::set<int> ways(made_.ways_in.begin(), made_.ways_in.end());
        for (const Block& b : blocks_of(u_.code, u_.values.size() + kFirstVirtual, u_.labels)) {
            bool is_way = false;
            for (std::size_t at = b.begin; at < b.end && u_.code[at].op == Mop::Label; ++at) is_way = is_way || ways.contains(u_.code[at].label);
            if (!is_way) continue;
            for (auto& [part, k] : parts_)
                if (k.value != kNoReg && !k.reached && b.live_in.has(k.value)) k.reached = more = true;
        }
        return more;
    }
    void put(Mop op, Operand a, Operand b, int size = 4) {
        Ins i;
        i.op = op;
        i.a = a;
        i.b = b;
        i.size = size;
        u_.code.push_back(std::move(i));
    }
    void copy(Reg to, Reg from) { put(Mop::Mov, in(to), in(from)); }
    static Operand part_of(int place, int at) {
        Operand o;
        o.kind = Operand::Kind::Memory;
        o.local = place;
        o.value = at;
        return o;
    }

    void entry() {
        for (std::size_t p = 0; p < made_.places.size(); ++p) {
            const Reg passed = made_.places[p].passed;
            if (passed == kNoReg) continue;
            const auto part = parts_.find({static_cast<int>(p), 0});
            if (part != parts_.end() && part->second.value != kNoReg) copy(part->second.value, passed);
            if (part != parts_.end() && part->second.value != kNoReg && !part->second.again) continue;
            if (part != parts_.end() || u_.slots[p].is_array) put(Mop::Mov, part_of(static_cast<int>(p), 0), in(passed));
        }
        for (const auto& [part, k] : parts_)
            if (k.value != kNoReg && u_.slots[static_cast<std::size_t>(part.first)].parameter) load(part, k);
    }
    void load(const Part& part, const Known& k) { put(Mop::Mov, in(k.value), part_of(part.first, part.second), std::max(k.read, k.written)); }

    void instruction(Ins i) {
        for (Operand* o : {&i.a, &i.b, &i.c}) {
            if (!o->is_memory() || o->local < 0) continue;
            const auto part = parts_.find({o->local, o->value});
            if (part == parts_.end() || part->second.value == kNoReg) continue;
            // What the C never sets is 0 where it is asked for: it would keep a register from the beginning of the function.
            if (part->second.never_set && made_.places[static_cast<std::size_t>(o->local)].left_over.reg < 0) put(Mop::Mov, in(part->second.value), number(0));
            *o = in(part->second.value);
        }
        each_register(i, [&](Reg& r) {
            if (r <= EBX) r = now_[r];
        });
        RegSet given = 0, made = 0;
        if (i.op == Mop::Cdq) {
            given = bit(EAX);
            made = bit(EDX);
        } else if (i.op == Mop::Div || i.op == Mop::Idiv) given = made = bit(EAX) | bit(EDX);
        else if (is_call(i)) {
            given = i.takes;
            made = bit(EAX) | bit(EDX) | i.changes;
            if (has_assembly_) made |= bit(ECX);      // (what it held is gone)
            i.pops = std::exchange(i.pushed, 0);
        } else if (i.op == Mop::Raw) {
            given = i.takes;
            made = i.changes;
        } else if (is_shift(i.op) && i.b.is_register()) {
            given = bit(ECX);
            i.b = in(ECX);
        } else if (i.op == Mop::ReturnPart) given = i.takes;
        for (const Reg r : kHolding)
            if (given & bit(r)) copy(r, now_[r]);
        if (i.is_assembly) {
            for (std::size_t k = 0; k < kCopying.size(); ++k)
                if (i.takes & bit(kCopying[k])) copy(kCopying[k], copying_[k]);
        }
        // (who called the part finds these as they were)
        if (i.op == Mop::ReturnPart) i.takes |= bit(EBX) | bit(ESI) | bit(EDI);
        const int label = i.op == Mop::Label ? i.label : -1;
        const std::vector<Reg> written = has_assembly_ ? effects_of(i).writes : std::vector<Reg>{};
        u_.code.push_back(std::move(i));
        for (const Reg r : kHolding)
            if (made & bit(r)) copy(now_[r], r);
        for (std::size_t k = 0; k < kCopying.size(); ++k)
            if (std::ranges::find(written, kCopying[k]) != written.end()) copy(copying_[k], kCopying[k]);
        if (label >= 0 && std::ranges::find(made_.ways_in, label) != made_.ways_in.end())
            for (const auto& [part, k] : parts_)
                if (k.value != kNoReg && k.again) load(part, k);
    }

    FramedCode& made_;
    Unit u_;
    std::map<Part, Known> parts_;
    std::vector<std::set<int>> named_in_;      // of each place: the parts of the function
    std::vector<bool> has_address_;
    std::set<int> is_split_;                    // the places whose bytes are several values
    std::array<Reg, 4> now_{};          // the value that stands for each of kHolding
    std::array<Reg, 2> copying_{};      // ... and of kCopying, for assembly alone
    bool has_assembly_ = false;
};

}  // namespace

// A byte or two that are loaded to be compared, or to have their bits looked at, are looked at where they are.
void test_in_memory(Unit& u) {
    for (const Block& b : blocks_of(u.code, u.values.size() + kFirstVirtual, u.labels)) {
        if (b.end - b.begin < 3 || u.code[b.end - 1].op != Mop::JumpIf) continue;
        if (flags_wanted_after(u.code, b.end - 1)) continue;      // (another jump looks at the same comparison)
        Ins &load = u.code[b.end - 3], &look = u.code[b.end - 2], &jump = u.code[b.end - 1];
        if (load.op != Mop::MovZero || !load.b.is_memory() || load.b.is_volatile || !look.a.is_register() || look.a != load.a || b.live_out.has(load.a.reg)) continue;
        const bool with_itself = look.op == Mop::Test && look.b == look.a, with_number = look.b.is_number() && look.b.value >= 0 && look.b.value < (load.size == 1 ? 0x100 : 0x10000);
        if (look.size != 4 || (!with_itself && !(with_number && (look.op == Mop::Cmp || look.op == Mop::And)))) continue;
        const bool equal = jump.condition == Condition::Equal || jump.condition == Condition::NotEqual;
        if (look.op == Mop::And && !equal) continue;
        // (both were numbers without a sign in 4 bytes)
        switch (jump.condition) {
        case Condition::Less: jump.condition = Condition::Below; break;
        case Condition::LessEqual: jump.condition = Condition::BelowEqual; break;
        case Condition::Greater: jump.condition = Condition::Above; break;
        case Condition::GreaterEqual: jump.condition = Condition::AboveEqual; break;
        case Condition::Equal: case Condition::NotEqual: case Condition::Below: case Condition::BelowEqual: case Condition::Above: case Condition::AboveEqual: break;
        default: continue;
        }
        int value = with_itself ? 0 : look.b.value;
        int size = load.size;
        if (look.op == Mop::And && value < 0x100) size = 1;
        look.op = look.op == Mop::And ? Mop::Test : Mop::Cmp;
        look.size = size;
        look.a = load.b;
        look.b = number(size == 1 ? static_cast<std::int8_t>(value) : static_cast<std::int16_t>(value));
        load = {};
    }
    std::erase_if(u.code, [](const Ins& i) { return i.op == Mop::Nothing; });
}

void say_shorter(std::vector<Ins>& code) {
    const auto of_stack = [](const Ins& i) { return i.a.is_register() && i.a.reg == ESP; };
    std::vector<Ins> now;
    for (std::size_t at = 0; at < code.size(); ++at) {
        Ins& i = code[at];
        // what a call was given is taken off into ECX, which the call has lost
        if (i.op == Mop::Add && of_stack(i) && i.b.is_number() && (i.b.value == 4 || i.b.value == 8) && !now.empty() && is_call(now.back())) {
            Ins pop;
            pop.op = Mop::Pop;
            pop.a = in(ECX);
            now.insert(now.end(), static_cast<std::size_t>(i.b.value / 4), pop);
            continue;
        }
        if (i.op == Mop::Mov && of_stack(i) && i.b.is_register() && i.b.reg == EBP && at + 1 < code.size() && code[at + 1].op == Mop::Pop && code[at + 1].a.reg == EBP) {
            Ins leave;
            leave.op = Mop::Raw;
            leave.bytes = {0xC9};
            now.push_back(std::move(leave));
            ++at;
            continue;
        }
        now.push_back(std::move(i));
    }
    code = std::move(now);
}

namespace {

std::optional<std::vector<Ins>> shorten_once(FramedCode& made, std::string* steps) {
    const auto show = [&](const char* step, const Unit& u) {
        if (steps != nullptr) *steps += std::string("-- ") + step + "\n" + text_of(u.code);
    };
    try {
        Freed freed(made);
        if (freed.has_unknown()) throw NotYet("an instruction of its own");
        Unit u = freed.run();
        show("freed", u);
        move_to_jumps(u);
        tidy(u);
        show("tidied", u);
        colour(u);
        reload_less(u);
        fold(u);
        drop_jumps(u);
        if (u.shortest) test_in_memory(u);
        if (u.favour_size) share_ends(u);
        else if (!u.keeps_frame) return_in_place(u);
        drop_jumps(u);
        if (!u.favour_size) {
            shift_in_copying(u);
            take_turns(u);
            widen_in_two_steps(u);
        }
        u.check_stack = made.check_stack;
        made.is_large = !u.keeps_frame && u.check_stack == 0 && is_over_a_page(u);
        if (made.is_large) throw NotYet("a frame of more than a page");
        if (u.keeps_frame) u.framed = true;
        else add_entry_and_exit(u);
        show("folded", u);
        if (!u.favour_size) schedule(u);
        if (u.keeps_frame) {
            made.size = place_from_ebp(u, made.size);
            for (std::size_t p = 0; p < made.places.size(); ++p)
                if (!made.places[p].parameter) made.places[p].at = u.slots[p].offset;
        } else place_operands(u);
        if (!u.keeps_frame) jump_to_last_calls(u.code, &Ins::pops);     // (else its way out is not there yet)
        if (u.shortest) say_shorter(u.code);
        made.homes = homes_of(u, made.places.size());
        made.no_frame = no_frame_of(u);
        made.labels = u.labels;
        return std::move(u.code);
    } catch (const NotYet& e) {
        if (steps != nullptr) *steps += std::string("-- not shortened: ") + e.what() + "\n";
        return std::nullopt;
    }
}

}  // namespace

std::optional<std::vector<Ins>> shorten(FramedCode& made, std::string* steps) {
    const bool may_choose = made.shortest && !made.keeps_frame && !made.asks_frame;
    if (!may_choose) return shorten_once(made, steps);
    // A register more, or EBP for what is on the stack, which is 1 to 4 bytes shorter each time: whichever is the shorter code.
    FramedCode framed = made;
    std::optional<std::vector<Ins>> code = shorten_once(made, steps);
    if (!code || !made.no_frame || made.no_frame->room == 0) return code;
    framed.asks_frame = true;
    std::optional<std::vector<Ins>> other = shorten_once(framed, steps);
    const auto size = [](const std::vector<Ins>& c, int labels) { return encode(c, labels, false).bytes.size(); };
    if (!other || size(*other, framed.labels) >= size(*code, made.labels)) return code;
    made = std::move(framed);
    return other;
}

}  // namespace cb::build::codegen32
