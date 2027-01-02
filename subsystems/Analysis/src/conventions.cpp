// cb-unity: alone  (it names helpers after the passes of the analysis; structures.cpp has a stack_delta of its own)
#include "analyze/conventions.hpp"

#include <algorithm>
#include <format>
#include <map>
#include <optional>
#include <set>
#include <unordered_map>

#include "core/crypto.hpp"
#include "core/intmath.hpp"
#include "core/text.hpp"

namespace cb::analyze::conventions {

namespace {

// The registers a 32-bit function may be passed values in.
constexpr std::string_view kInputRegisters[] = {"eax", "ecx", "edx", "ebx", "esi", "edi"};

// How far the entry sequence reaches, and how many paths and instructions the search for register inputs may follow.
constexpr std::size_t kEntryInstructions = 12;
constexpr int kInputSearchBudget = 90;
constexpr int kInputSearchBranchDepth = 3;
// How far before a return the result of the function is looked for.
constexpr int kResultLookBack = 12;
// How many instructions after a call the caller's use of the result is looked for.
constexpr std::size_t kUseLookAhead = 5;

// A register pushed in the first few instructions counts as an input when the callers load it at least this often.
constexpr std::int64_t kPushedInputSites = 2;

bool is_input(const std::string& reg) { return std::find(std::begin(kInputRegisters), std::end(kInputRegisters), reg) != std::end(kInputRegisters); }

std::string_view fam(const std::string& reg) { return family(reg); }

// The value of an operand's `size` bytes as a signed number.
std::int64_t sign_extended(std::int64_t value, int size) {
    const int bits = 8 * size;
    if (bits <= 0 || bits > 63) return value;
    return (value >> (bits - 1)) != 0 ? value - (std::int64_t{1} << bits) : value;
}

bool same_operand(const Operand& a, const Operand& b) {
    return a.kind == b.kind && a.reg == b.reg && a.base == b.base && a.index == b.index && a.seg == b.seg && a.value == b.value &&
           a.scale == b.scale && a.size == b.size;
}

bool is_register(const Operand& op) { return op.kind == Operand::Kind::Register; }
bool is_immediate(const Operand& op) { return op.kind == Operand::Kind::Immediate; }
bool is_memory(const Operand& op) { return op.kind == Operand::Kind::Memory; }

// add/sub esp, K
bool is_esp_immediate(const Instruction& ins) {
    return ins.operands.size() == 2 && is_register(ins.operands[0]) && fam(ins.operands[0].reg) == "esp" && is_immediate(ins.operands[1]);
}

bool starts(const std::string& s, std::string_view prefix) { return s.starts_with(prefix); }

struct Frame {
    bool framed = false;
    std::int64_t local = 0;
    std::vector<std::string> saved;
};

// The entry sequence: what it saves, whether it builds a frame, how many bytes of locals it makes room for.
Frame frame_of(const Function& fn) {
    Frame f;
    std::vector<std::string> saved;
    for (std::size_t k = 0; k < fn.insns.size() && k < kEntryInstructions; ++k) {
        const Instruction& ins = fn.insns[k];
        const std::string& mn = ins.mnemonic;
        const auto& ops = ins.operands;
        if (mn == "push" && !ops.empty() && is_register(ops[0])) {
            const std::string r(fam(ops[0].reg));
            if ((r == "ebx" || r == "esi" || r == "edi" || (r == "ebp" && !f.framed)) && std::find(saved.begin(), saved.end(), r) == saved.end()) {
                saved.push_back(r);
                continue;
            }
            if (r == "ds" || r == "es") continue;
            break;
        }
        if (mn == "mov" && ops.size() == 2 && is_register(ops[0]) && is_register(ops[1]) && fam(ops[0].reg) == "ebp" && fam(ops[1].reg) == "esp") {
            f.framed = true;
        } else if (mn == "enter" && !ops.empty()) {
            f.framed = true;
            f.local = ops[0].value;
        } else if ((mn == "sub" || mn == "add") && is_esp_immediate(ins)) {
            const std::int64_t n = sign_extended(ops[1].value, ops[1].size);
            f.local = std::max(f.local, mn == "sub" ? n : -n);
        } else if (!(mn == "inc" || mn == "nop" || mn == "pop" ||
                     (mn == "mov" && !ops.empty() && is_register(ops[0]) &&
                      (fam(ops[0].reg) == "eax" || fam(ops[0].reg) == "edi" || fam(ops[0].reg) == "ds" || fam(ops[0].reg) == "es")) ||
                     (mn == "mov" && ops.size() == 2 && is_register(ops[0]) && (fam(ops[0].reg) == "ecx" || fam(ops[0].reg) == "edx") &&
                      is_memory(ops[1]) && fam(ops[1].base) == "esp"))) {   // (`push ebp; mov edx, [esp+8]; mov ebp, esp`: Visual C++ 2.0 for the Pentium)
            break;   // past the entry sequence
        }
    }
    f.local = std::max<std::int64_t>(f.local, 0);
    for (const std::string& r : saved)
        if (r != "ebp") f.saved.push_back(r);
    return f;
}

// The argument slots read by ESP before the frame is there (`push ebp; mov eax, [esp+8]; mov ebp, esp`), with the widest read of each.
std::map<std::int64_t, std::int64_t> slots_before_frame(const Function& fn, std::int64_t word) {
    std::map<std::int64_t, std::int64_t> slots;
    std::int64_t depth = 0;
    for (const Instruction& ins : fn.insns) {
        const auto& ops = ins.operands;
        if (ins.flow != Flow::None || ins.mnemonic == "enter") break;
        if (ins.mnemonic == "mov" && ops.size() == 2 && is_register(ops[0]) && fam(ops[0].reg) == "ebp") break;
        for (const Operand& op : ops)
            if (ins.mnemonic != "lea" && is_memory(op) && !op.base.empty() && fam(op.base) == "esp" && op.index.empty() && op.value >= depth + word) {
                std::int64_t& slot = slots[op.value - depth - word];
                slot = std::max<std::int64_t>(slot, op.size);
            }
        const auto delta = stack_delta(ins);
        if (!delta) break;
        depth += *delta;
    }
    return slots;
}

// The argument slots the code reads, by their offset from the first argument, with the widest read of each. With a frame the
// slots are [ebp + n]; without one, [esp + n] followed through the entry code (what is pushed moves the offset).
std::map<std::int64_t, std::int64_t> argument_slots(const Function& fn, bool framed, std::int64_t first, std::int64_t word) {
    std::map<std::int64_t, std::int64_t> slots;
    const auto widest = [&](std::int64_t offset, std::int64_t size) {
        std::int64_t& slot = slots[offset];
        slot = std::max(slot, size);
    };
    if (framed) {
        if (word == 4) slots = slots_before_frame(fn, word);
        for (const Instruction& ins : fn.insns)
            for (const Operand& op : ins.operands)
                if (is_memory(op) && !op.base.empty() && fam(op.base) == "ebp" && op.index.empty() && op.value >= first) widest(op.value - first, op.size);
        return slots;
    }
    std::int64_t depth = 0;   // no frame: follow the stack through the entry code
    for (const Instruction& ins : fn.insns) {
        if (ins.flow == Flow::Call || ins.flow == Flow::Jump || ins.flow == Flow::Return) break;
        for (const Operand& op : ins.operands)
            if (is_memory(op) && !op.base.empty() && fam(op.base) == "esp" && op.index.empty() && op.value >= depth + first - word)
                widest(op.value - depth - (first - word), op.size);
        const auto delta = stack_delta(ins);
        if (!delta) break;
        depth += *delta;
    }
    return slots;
}

// Does the instruction set its register to a constant (xor r,r; or r,-1; and r,0)? Then it reads nothing.
bool sets_constant(const Instruction& ins) {
    const auto& ops = ins.operands;
    if (ops.size() != 2 || !is_register(ops[0])) return false;
    if (ins.mnemonic == "xor" || ins.mnemonic == "sub" || ins.mnemonic == "sbb") return same_operand(ops[0], ops[1]);
    if (!is_immediate(ops[1])) return false;
    return (ins.mnemonic == "or" && sign_extended(ops[1].value, ops[1].size) == -1) || (ins.mnemonic == "and" && ops[1].value == 0);
}

std::unordered_map<Va, std::size_t> index_of(const Function& fn) {
    std::unordered_map<Va, std::size_t> index;
    for (std::size_t k = 0; k < fn.insns.size(); ++k) index[fn.insns[k].addr] = k;
    return index;
}

// The scratch registers (EAX, ECX, EDX) a call of each function may change: those its own code writes, or all three when it
// calls anything itself. A call of one that leaves ECX alone does not end the caller's use of it -- Visual C++'s _EH_prolog3
// and _SEH_prolog4 build the caller's frame and never touch ECX, and a method that starts with one still has its object there
// after it (Bejeweled Twist: 771 methods were read as taking nothing, `this` an unset `in_ECX`).
using Clobbers = std::unordered_map<Va, std::set<std::string>>;
Clobbers scratch_clobbers(Image& image) {
    Clobbers out;
    for (const Va start : std::vector<Va>(image.functions())) {
        const Function& fn = image.function(start);
        std::set<std::string> regs;
        std::set<Va> own;
        for (const Instruction& ins : fn.insns) own.insert(ins.addr);
        const auto scratch = [&](std::string_view r) { if (r == "eax" || r == "ecx" || r == "edx") regs.insert(std::string(r)); };
        for (const Instruction& ins : fn.insns) {
            // (a call, or a jump out of the function or through a register: what runs next is not known)
            if (ins.flow == Flow::Call || ((ins.flow == Flow::Jump || ins.flow == Flow::CondJump) && (!ins.target || !own.contains(*ins.target)))) {
                regs = {"eax", "ecx", "edx"};
                break;
            }
            for (const std::string& r : ins.writes) scratch(fam(r));
            if (ins.mnemonic == "pop" && !ins.operands.empty() && is_register(ins.operands[0])) scratch(fam(ins.operands[0].reg));
        }
        if (!fn.insns.empty()) out.emplace(start, std::move(regs));
    }
    return out;
}

// The registers the function reads before writing them, along every path from its start (a bounded search: the budget
// counts instructions followed).
// What each function of the module takes off the stack as it returns, where every `ret` says the same and it is not nothing.
using Removes = std::unordered_map<Va, std::int64_t>;

// Whether the register pushed at fn.insns[at] is an argument of the next call: so many bytes go off the stack for the call that it is among them, and
// nothing uses its place before (a local's room is written or its address taken; a float argument's is stored to). WANGIMG's 40E830, `push eax / push 3 /
// push 11h / push ecx / call SetProperty / add esp, 10h`, hands its object on; its callers gave it none. How much a call through a register or an import's
// slot takes off is not known here; a register pushed straight after a constant is given to it all the same, unless it is popped back after the call: nobody
// saves a register between two arguments (GDI32's BFF461B7, `push 2Ah / push ecx / push eax / call esi`, which copies what ECX points at).
bool pushed_for_a_call(const Function& fn, std::size_t at, const Removes& removes) {
    std::int64_t above = 0;   // bytes pushed after it
    const bool after_a_constant = at > 0 && fn.insns[at - 1].addr + fn.insns[at - 1].size == fn.insns[at].addr && fn.insns[at - 1].mnemonic == "push" &&
                                  !fn.insns[at - 1].operands.empty() && is_immediate(fn.insns[at - 1].operands[0]);
    const auto touches = [&above](const Instruction& ins) {
        return std::ranges::any_of(ins.operands, [&](const Operand& o) {
            if (is_memory(o)) return fam(o.index) == "esp" || (fam(o.base) == "esp" && (!o.index.empty() || ins.mnemonic == "lea" || o.value < above + 4));
            return is_register(o) && fam(o.reg) == "esp";
        });
    };
    const auto follows = [&fn](std::size_t i) { return i + 1 < fn.insns.size() && fn.insns[i + 1].addr == fn.insns[i].addr + fn.insns[i].size; };
    std::size_t i = at;
    for (;;) {
        if (!follows(i)) return false;
        const Instruction& ins = fn.insns[++i];
        if (touches(ins)) return false;
        if (ins.flow == Flow::Call) break;
        if (ins.flow != Flow::None) return false;
        if (ins.mnemonic == "push") above += 4;
        else if (ins.writes.contains("esp") || ins.mnemonic.starts_with("pop")) return false;
    }
    if (fn.insns[i].target)
        if (const auto own = removes.find(*fn.insns[i].target); own != removes.end()) return own->second > above;
    if (after_a_constant && !fn.insns[i].target) {
        for (std::size_t k = i; follows(k);) {
            const Instruction& after = fn.insns[++k];
            if (after.mnemonic == "pop" && !after.operands.empty() && is_register(after.operands[0]) && fam(after.operands[0].reg) == fam(fn.insns[at].operands[0].reg)) return false;
            if (after.flow != Flow::None || after.mnemonic == "push") break;
        }
        return true;
    }
    for (int n = 0; n < 3 && follows(i); ++n) {
        const Instruction& after = fn.insns[++i];
        if (after.mnemonic == "add" && is_esp_immediate(after)) return sign_extended(after.operands[1].value, after.operands[1].size) > above;
        if (after.flow != Flow::None || after.mnemonic == "push" || after.mnemonic.starts_with("pop") || touches(after)) return false;
    }
    return false;
}

// The functions found to take a register: ECX, and those that take EDX beside it (__fastcall).
struct Takers {
    std::set<Va> ecx, edx;
};

// A call of a function that takes its object in ECX (`takers`), made while the function has not written ECX, passes its own ECX
// on: it is an input of the function too (`std::string::assign(const char*)`: it counts the characters and calls the member that
// takes the object and the count, the object in ECX all along). So with EDX, where the function takes ECX too: GDI32's BFF460ED reads its first argument
// and hands the second on untouched.
std::set<std::string> register_inputs(const Function& fn, const std::unordered_map<Va, std::size_t>& index, const Clobbers& clobbers,
                                      const Takers* takers = nullptr, const Removes* removes = nullptr) {
    std::set<std::string> found;
    bool hands_edx_on = false;
    std::set<std::pair<std::size_t, std::set<std::string>>> seen;
    struct Path {
        bool live;
        std::size_t at;
        std::set<std::string> written;
        int depth;
    };
    std::vector<Path> work{{true, 0, {}, 0}};
    int budget = kInputSearchBudget;
    while (!work.empty() && budget > 0) {
        Path path = std::move(work.back());
        work.pop_back();
        bool live = path.live;
        std::size_t i = path.at;
        std::set<std::string> written = std::move(path.written);
        while (live && i < fn.insns.size() && budget > 0) {
            auto key = std::make_pair(i, written);
            if (seen.contains(key)) break;
            seen.insert(std::move(key));
            --budget;
            const Instruction& ins = fn.insns[i];
            const auto& ops = ins.operands;
            const bool zeroing = sets_constant(ins);
            // (an instruction that does nothing -- the compiler's padding before a loop, `lea ebx, [ebx]`, `lea esi, [esi + 0]`,
            // `mov edi, edi` -- reads no input: counted, the register made a function that takes its object in ECX a "register" one)
            const bool padding = ops.size() == 2 && is_register(ops[0]) &&
                                 ((ins.mnemonic == "lea" && is_memory(ops[1]) && ops[1].base == ops[0].reg && ops[1].index.empty() && ops[1].value == 0) ||
                                  (ins.mnemonic == "mov" && is_register(ops[1]) && ops[1].reg == ops[0].reg));
            if (padding) {
                const auto next = index.find(ins.addr + ins.size);
                live = next != index.end();
                if (live) i = next->second;
                continue;
            }
            if ((ins.mnemonic != "push" && !zeroing) || (ins.mnemonic == "push" && !ops.empty() && is_memory(ops[0]))) {
                for (const std::string& r : ins.reads)
                    if (is_input(r) && !written.contains(r)) found.insert(r);
            }
            if (removes != nullptr && ins.mnemonic == "push" && !ops.empty() && is_register(ops[0]))
                if (const std::string r(fam(ops[0].reg)); (r == "ecx" || r == "edx") && !written.contains(r) && pushed_for_a_call(fn, i, *removes)) found.insert(r);
            if (ins.flow == Flow::Call) {
                if (takers != nullptr && ins.target) {
                    if (takers->ecx.contains(*ins.target) && !written.contains("ecx")) found.insert("ecx");
                    if (takers->edx.contains(*ins.target) && !written.contains("edx")) hands_edx_on = true;
                }
                const auto callee = ins.target ? clobbers.find(*ins.target) : clobbers.end();
                // (EAX and EDX are what it returns, read after it as its result; only ECX can come through a call unchanged)
                written.insert({"eax", "edx"});
                if (callee == clobbers.end() || callee->second.contains("ecx")) written.insert("ecx");
            } else if (ins.flow == Flow::Return) {
                break;
            }
            for (const std::string& r : ins.writes)
                if (is_input(r)) written.insert(r);
            if (ins.mnemonic == "pop" && !ops.empty() && is_register(ops[0])) written.insert(std::string(fam(ops[0].reg)));
            if (ins.flow == Flow::Jump) {
                live = false;
                if (ins.target) {
                    const auto target = index.find(*ins.target);
                    if (target != index.end()) {
                        live = true;
                        i = target->second;
                    }
                }
                continue;
            }
            if (ins.flow == Flow::CondJump && ins.target && path.depth < kInputSearchBranchDepth) {
                const auto target = index.find(*ins.target);
                if (target != index.end()) work.push_back({true, target->second, written, path.depth + 1});
            }
            const auto next = index.find(ins.addr + ins.size);
            live = next != index.end();
            if (live) i = next->second;
        }
    }
    if (hands_edx_on && found.contains("ecx")) found.insert("edx");
    return found;
}

// Visual C++'s memmove copies backwards after `neg edx / and edx, 3`, the bytes up to a whole double word -- of EDX, which holds the place only on the way
// forwards. Whatever its caller left there, it copies the same: no argument (as one, each call in C passed four to the runtime's own three).
bool any_edx_does(const Function& fn, const std::unordered_map<Va, std::size_t>& index, const Clobbers& clobbers) {
    Function without = fn;
    bool any = false;
    for (std::size_t i = 0; i + 1 < without.insns.size(); ++i) {
        Instruction& ins = without.insns[i];
        const Instruction& next = without.insns[i + 1];
        if (ins.mnemonic != "neg" || ins.operands.size() != 1 || !is_register(ins.operands[0]) || ins.operands[0].reg != "edx") continue;
        if (next.mnemonic != "and" || next.operands.size() != 2 || !same_operand(ins.operands[0], next.operands[0]) || !is_immediate(next.operands[1]) || next.operands[1].value != 3) continue;
        ins.reads.clear();
        any = true;
    }
    return any && !register_inputs(without, index, clobbers).contains("edx");
}

// Whether the zero flag a function is entered with is never looked at although a repeated compare seems to: `mov ecx, 10h / repe cmpsb / jne` leaves the flag
// as it was only for a count of 0. True for a function with such compares, each behind its own count in the straight line before it, the first of them before
// anything goes by the flags.
bool any_zero_flag_does(const Function& fn) {
    static constexpr std::string_view kSets[] = {"cmp", "test", "add", "sub", "and", "or", "xor", "inc", "dec", "neg"};
    const auto repeated = [](const Instruction& in) {
        return in.mnemonic.starts_with("rep") && (in.mnemonic.str().find("cmps") != std::string::npos || in.mnemonic.str().find("scas") != std::string::npos);
    };
    bool any = false, set = false;   // (set: the flags are the function's own by now)
    for (std::size_t i = 0; i < fn.insns.size(); ++i) {
        const Instruction& ins = fn.insns[i];
        if (repeated(ins)) {
            bool counted = false;
            for (std::size_t k = i; k > 0 && !counted;) {
                const Instruction& before = fn.insns[--k];
                if (before.flow != Flow::None || before.addr + before.size != fn.insns[k + 1].addr) break;
                if (!before.writes.contains("ecx")) continue;
                counted = before.operands.size() == 2 && is_register(before.operands[0]) && before.operands[0].reg == "ecx" && is_immediate(before.operands[1]) &&
                          ((before.mnemonic == "mov" && before.operands[1].value != 0) || (before.mnemonic == "or" && static_cast<std::int8_t>(before.operands[1].value) == -1));
                if (!counted) break;
            }
            if (!counted) return false;
            any = set = true;
        } else if (!set) {
            if (std::ranges::find(kSets, ins.mnemonic) != std::end(kSets)) set = true;
            else if (ins.flow != Flow::None || ins.mnemonic.starts_with("set") || ins.mnemonic.starts_with("cmov") || ins.mnemonic == "pushfd" || ins.mnemonic == "lahf") return false;
        }
    }
    return any;
}

// What a return leaves in eax, as far as the code before it says.
enum class Sets { Unknown, Call, Value, Constant };
struct ReturnKind {
    Sets sets = Sets::Unknown;
    std::int64_t value = 0;
    bool wide = false;   // edx is written too
    bool flt = false;    // a float instruction was the last thing to touch the stack top, and it left a value
    std::int64_t float_bytes = 8;   // what that instruction leaves: 4 when it loads a float from memory, else a double
};

// Every return of the function: the bytes it pops, and what it leaves.
void returns_of(const Function& fn, std::vector<std::int64_t>& pops, std::vector<ReturnKind>& kinds) {
    std::unordered_set<Va> labels;
    for (const Instruction& ins : fn.insns)
        if ((ins.flow == Flow::CondJump || ins.flow == Flow::Jump) && ins.target) labels.insert(*ins.target);
    for (int i = 0; i < static_cast<int>(fn.insns.size()); ++i) {
        const Instruction& ins = fn.insns[static_cast<std::size_t>(i)];
        if (ins.flow != Flow::Return) continue;
        pops.push_back(ins.operands.empty() ? 0 : ins.operands[0].value);
        ReturnKind k;
        int float_left = -1;   // not seen
        for (int j = i - 1; j > std::max(-1, i - kResultLookBack); --j) {
            const Instruction& before = fn.insns[static_cast<std::size_t>(j)];
            const std::string& mn = before.mnemonic;
            if (mn[0] == 'f' && float_left < 0 && mn != "fwait" && mn != "fnclex" && mn != "fldcw" && mn != "fnstcw" && mn != "fstcw")
            {
                float_left = !(starts(mn, "fstp") || starts(mn, "fistp") || mn == "fcompp" || mn == "fucompp");
                if (mn == "fld" && !before.operands.empty() && is_memory(before.operands[0]) && before.operands[0].size == 4) k.float_bytes = 4;
            }
            if (before.writes.contains("edx") && before.flow != Flow::Call && mn != "pop" && mn != "cdq" && mn != "cwd") k.wide = true;
            if (before.flow == Flow::Call) {
                k.sets = Sets::Call;
                break;
            }
            if (before.writes.contains("eax") && mn != "pop") {
                // (EAX written before the value left on the float stack: working, not the result -- `idiv ecx ... fild; fdiv;
                // fld; ret`)
                if (float_left > 0) break;
                const auto& ops = before.operands;
                if ((mn == "xor" || mn == "sub") && ops.size() == 2 && same_operand(ops[0], ops[1])) {
                    k.sets = Sets::Constant;
                    k.value = 0;
                } else if (mn == "mov" && ops.size() > 1 && is_immediate(ops[1])) {
                    k.sets = Sets::Constant;
                    k.value = ops[1].value;
                } else if (mn == "or" && ops.size() > 1 && is_immediate(ops[1]) && sign_extended(ops[1].value, ops[1].size) == -1) {
                    k.sets = Sets::Constant;
                    k.value = -1;
                } else {
                    k.sets = Sets::Value;
                }
                break;
            }
            if (before.flow == Flow::Jump || before.flow == Flow::Return || (labels.contains(before.addr) && j < i - 1)) break;
        }
        k.flt = float_left > 0;
        kinds.push_back(k);
    }
}

// The plain `ret` of a `__finally` or of an `__except`'s question leads back to the runtime library, not to the function's caller: where a function with an exception frame has
// another that removes something, only that one counts. (FTSRCH's CTokenList::ConstructSortKeys: `ret` behind its `__finally`, `ret 4` at its end; with the
// smaller of the two it had no argument.)
void leave_out_handlers(const Function& fn, std::vector<std::int64_t>& pops) {
    if (std::ranges::count(pops, 0) == 0 || std::ranges::count(pops, 0) == std::ssize(pops)) return;
    const bool frame = std::ranges::any_of(fn.insns, [](const Instruction& ins) {
        return std::ranges::any_of(ins.operands, [](const Operand& o) { return is_memory(o) && o.seg == "fs" && o.base.empty() && o.index.empty() && o.value == 0; });
    });
    if (frame) std::erase(pops, 0);
}

// How many numbers an instruction leaves on the coprocessor's stack more than it found there; nullopt where that cannot be told.
std::optional<int> x87_delta(const Instruction& ins) {
    const std::string mn = ins.mnemonic.str();
    if (mn == "emms" || mn == "femms" || mn == "fxrstor") return std::nullopt;
    if (!mn.starts_with('f')) return 0;
    for (const std::string_view none : {"finit", "fninit", "fsave", "fnsave", "frstor", "ffree", "ffreep", "fincstp", "fdecstp", "fldenv"})
        if (mn == none) return std::nullopt;
    if (mn == "fldcw") return 0;
    if (mn.starts_with("fld") || mn == "fild" || mn == "fbld" || mn == "fptan" || mn == "fsincos" || mn == "fxtract") return 1;
    if (mn == "fcompp" || mn == "fucompp") return -2;
    for (const std::string_view one : {"fstp", "fistp", "fisttp", "fbstp", "fcomp", "fucomp", "ficomp", "fcomip", "fcompi", "fucomip", "fucompi", "faddp", "fmulp", "fsubp", "fsubrp", "fdivp", "fdivrp",
                                       "fpatan", "fyl2x", "fyl2xp1"})
        if (mn == one) return -1;
    return 0;
}

// The same of a call of one of the compiler's own helpers, by its name.
std::optional<int> x87_delta_of_helper(std::string_view name) {
    while (name.starts_with("__")) name.remove_prefix(1);
    if (name.starts_with("_ftol")) return -1;
    if (name.starts_with("_CI")) return name == "_CIpow" || name == "_CIfmod" || name == "_CIatan2" ? -1 : 0;
    if (name.starts_with("_adj_")) return name == "_adj_fpatan" ? -1 : name == "_adj_fptan" ? 1 : 0;
    return std::nullopt;
}

// Where a jump or call goes: its direct target, or the import its `[address]` operand names.
std::optional<Va> destination(const Image& image, const Instruction& ins) {
    if (ins.target) return ins.target;
    if (!ins.operands.empty() && is_memory(ins.operands[0]) && ins.operands[0].base.empty() && ins.operands[0].index.empty() &&
        image.is_import(ins.operands[0].value))
        return ins.operands[0].value;
    return std::nullopt;
}

// The functions whose result is on the coprocessor's stack though no single way out shows it: one number more is there at the end than there was at the start,
// along every path, or along some where the others leave none (Performance Monitor's Counter_Counter_Common forgets a `return`). Its eGetTimeInterval:
// `fld 0 / jmp end`, `fdiv / end: mov esp, ebp / pop ebp / ret`; its callers took EAX for the seconds gone by, and every line of the chart was flat.
void give_floats_back(Image& image, Facts& facts) {
    std::map<Va, std::string> mathematics;   // (the C library's own in the program, by the tables they name themselves in)
    for (auto& [start, fact] : facts)
        if (const auto name = mathematics_of([&](Va at, std::int64_t n) { return image.read(at, n); }, start)) {
            mathematics.emplace(start, *name);
            if (!name->starts_with("_CI")) fact.result = ResultKind::Float, fact.float_bytes = 8;
        }
    std::map<Va, int> takes;   // (the functions without a name that take numbers of their caller's from that stack, as _ftol does: how many they leave more)
    const auto name_at = [&](Va place) -> std::string {
        if (const auto known = mathematics.find(place); known != mathematics.end()) return known->second;
        const auto fact = facts.find(place);
        if (fact != facts.end() && !fact->second.thunk_of) return fact->second.name;
        const std::string whole = fact != facts.end() ? *fact->second.thunk_of : image.import_name(place);
        return whole.substr(whole.find('!') + 1);
    };
    const auto of_call = [&](const Instruction& ins) -> int {
        const std::optional<Va> place = destination(image, ins);
        if (!place) return 0;
        const std::string name = name_at(*place);
        if (const auto helper = x87_delta_of_helper(name)) return *helper;
        const auto fact = facts.find(*place);
        if (fact != facts.end() && fact->second.result == ResultKind::Float) return 1;
        if (const auto known = takes.find(*place); known != takes.end()) return known->second;
        return (fact == facts.end() || fact->second.thunk_of) && float_library(name) ? 1 : 0;
    };
    // The depths a function can end with, from 0 at its start; nullopt where they cannot be told. (Below 0: numbers of its caller's.)
    const auto ends_of = [&](const Function& fn, int least) -> std::optional<std::set<int>> {
        const std::unordered_map<Va, std::size_t> index = index_of(fn);
        std::vector<std::set<int>> before(fn.insns.size());
        std::vector<std::pair<std::size_t, int>> work;
        std::set<int> ends;
        const auto flows = [&](Va to, int depth) {
            const auto at = index.find(to);
            if (at == index.end()) return false;
            if (before[at->second].insert(depth).second) work.emplace_back(at->second, depth);
            return true;
        };
        flows(fn.start, 0);
        while (!work.empty()) {
            auto [at, depth] = work.back();
            work.pop_back();
            const Instruction& ins = fn.insns[at];
            const std::optional<int> change = ins.flow == Flow::Call ? of_call(ins) : x87_delta(ins);
            if (!change || (depth += *change) < least || depth > 8) return std::nullopt;
            if (ins.flow == Flow::Return) ends.insert(depth);
            else if (ins.flow == Flow::Jump) {
                bool inside = ins.target && flows(*ins.target, depth);
                if (!ins.target)
                    for (const JumpTable& t : fn.tables)
                        if (t.site == ins.addr) {
                            inside = true;
                            for (const Va to : t.targets) flows(to, depth);
                            if (t.default_target) flows(*t.default_target, depth);
                        }
                if (!inside) ends.insert(depth + of_call(ins));
            } else {
                if (ins.flow == Flow::CondJump && ins.target && !flows(*ins.target, depth)) return std::nullopt;
                flows(ins.addr + ins.size, depth);
            }
        }
        return ends;
    };
    for (const auto& [start, fact] : facts) {
        const Function& fn = image.function(start);
        if (fact.result == ResultKind::Float || std::ranges::any_of(fn.insns, [](const Instruction& ins) { return ins.flow == Flow::Call; })) continue;
        if (const auto ends = ends_of(fn, -2); ends && ends->size() == 1 && *ends->begin() < 0) takes.emplace(start, *ends->begin());
    }
    for (bool more = true; more;) {
        more = false;
        for (auto& [start, fact] : facts) {
            if (fact.result == ResultKind::Float || takes.contains(start) || mathematics.contains(start)) continue;
            const auto ends = ends_of(image.function(start), 0);
            if (!ends || !ends->contains(1) || *ends->rbegin() != 1) continue;
            fact.result = ResultKind::Float;
            fact.float_bytes = 8;
            more = true;
        }
    }
}

bool ends_with_icase(std::string_view s, std::string_view suffix) { return text::iends_with(s, suffix); }

bool contains_icase(std::string_view s, std::string_view part) { return text::lower(s).find(text::lower(part)) != std::string::npos; }

// The name of a window, dialog, hook or enumeration procedure, by the way the SDK and its users spell one.
std::optional<std::string_view> procedure_by_name(const std::string& name) {
    if (name.empty() || starts(name, "sub_")) return std::nullopt;
    for (std::string_view tail : {"WNDPROC", "WINDOWPROC", "MDICHILDPROC", "FRAMEPROC", "SUBCLASSPROC"})
        if (ends_with_icase(name, tail)) return "window procedure";
    if (contains_icase(name, "WNDPROC")) return "window procedure";
    for (std::string_view tail : {"DLG", "DIALOG", "DLGPROC", "DIALOGPROC", "DLGFN", "DIALOGFN"})
        if (ends_with_icase(name, tail)) return "dialog procedure";
    if (contains_icase(name, "DLGPROC")) return "dialog procedure";
    for (std::string_view tail : {"HOOK", "HOOKPROC"})
        if (ends_with_icase(name, tail)) return "hook procedure";
    // ENUM, then letters, digits and underscores, ending in PROC
    if (ends_with_icase(name, "PROC")) {
        const std::string upper = text::upper(name);
        for (std::size_t p = upper.find("ENUM"); p != std::string::npos && p + 8 <= upper.size(); p = upper.find("ENUM", p + 1)) {
            const bool word = std::all_of(upper.begin() + static_cast<std::ptrdiff_t>(p), upper.end(),
                                          [](char c) { return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; });
            if (word) return "enumeration procedure";
        }
    }
    return std::nullopt;
}

// A function that calls what a callback calls, and removes what a callback removes, is one.
std::optional<std::string_view> procedure_by_calls(const std::vector<std::string>& apis, std::optional<std::int64_t> pop) {
    static const std::map<std::string, std::string_view> kCalls = {
        {"DEFWINDOWPROC", "window procedure"}, {"DEFMDICHILDPROC", "window procedure"}, {"DEFFRAMEPROC", "window procedure"},
        {"CALLWINDOWPROC", "window procedure"}, {"DEFDLGPROC", "dialog procedure"},      {"ENDDIALOG", "dialog procedure"},
        {"CALLNEXTHOOKEX", "hook procedure"},   {"DEFHOOKPROC", "hook procedure"}};
    for (const std::string& api : apis) {
        const std::size_t bang = api.rfind('!');
        if (bang == std::string::npos) continue;
        std::string key = text::upper(api.substr(bang + 1));
        while (!key.empty() && (key.back() == 'A' || key.back() == 'W')) key.pop_back();
        const auto it = kCalls.find(key);
        if (it == kCalls.end()) continue;
        const std::string_view kind = it->second;
        if (pop && (*pop == 10 || *pop == 16 || (kind == "hook procedure" && (*pop == 8 || *pop == 12)))) return kind;
    }
    return std::nullopt;
}

// The imports that take a va_list or a format and a list of arguments: a function that calls one and leaves its arguments
// to the caller is probably variadic.
bool takes_va_list(const std::string& api) {
    static const std::set<std::string> kNames = [] {
        std::set<std::string> names;
        for (std::string w1 : {"", "w"})   // [w]v[s][n][w]printf
            for (std::string s : {"", "s"})
                for (std::string n : {"", "n"})
                    for (std::string w2 : {"", "w"}) names.insert(w1 + "v" + s + n + w2 + "printf");
        for (std::string end : {"", "a", "w"}) names.insert("wvsprintf" + end);
        for (std::string n : {"", "n"})   // _vs[n][w]printf
            for (std::string w : {"", "w"}) names.insert("_vs" + n + w + "printf");
        for (std::string w : {"", "w"}) names.insert("vf" + w + "printf");
        for (std::string u : {"", "_"}) names.insert(u + "vsprintf");
        for (std::string end : {"a", "w"}) names.insert("formatmessage" + end);
        return names;
    }();
    const std::string lower = text::lower(api);
    if (kNames.contains(lower)) return true;
    for (std::size_t bang = lower.find('!'); bang != std::string::npos; bang = lower.find('!', bang + 1))
        if (kNames.contains(lower.substr(bang + 1))) return true;
    return false;
}

// The kind of inline string operation a `rep` instruction is.
std::optional<std::string_view> string_operation(const std::string& mn) {
    if (!starts(mn, "rep") || mn.size() < 5) return std::nullopt;
    const std::string_view kind = std::string_view(mn).substr(mn.size() - 5, 4);   // rep movsb -> "movs"
    if (kind == "movs") return "copy";
    if (kind == "stos") return "fill";
    if (kind == "scas") return "scan";
    if (kind == "cmps") return "compare";
    if (kind == "lods") return "load";
    return std::nullopt;
}

// How callers load ecx and edx before calling a function: the evidence that it takes them.
struct Loads {
    std::int64_t sites = 0, ecx = 0, edx = 0;
};

// The 16-bit entry sequence: what the first bytes say about how the loader and the stack walker treat the function.
std::vector<std::string> entry_notes(Image& image, Va start) {
    Bytes head_bytes = image.read(start, 8);
    const Bytes twelve = image.read(start, 12);
    std::vector<std::string> notes;
    const auto has_prefix = [](const Bytes& b, std::initializer_list<std::uint8_t> prefix) {
        return b.size() >= prefix.size() && std::equal(prefix.begin(), prefix.end(), b.begin());
    };
    if (has_prefix(head_bytes, {0x1E, 0x58, 0x90}) || has_prefix(head_bytes, {0x8C, 0xD8, 0x90})) {   // push ds; pop ax; nop  /  mov ax,ds; nop
        notes.emplace_back("exported entry (the loader patches in the data segment)");
        head_bytes.erase(head_bytes.begin(), head_bytes.begin() + std::min<std::size_t>(3, head_bytes.size()));
    }
    if (!head_bytes.empty() && head_bytes[0] == 0xB8) {   // mov ax,imm16 ... mov ds,ax
        const std::uint8_t mov_ds_ax[] = {0x8E, 0xD8};
        if (std::search(twelve.begin(), twelve.end(), std::begin(mov_ds_ax), std::end(mov_ds_ax)) != twelve.end())
            notes.emplace_back("loads its own data segment");
    }
    if (has_prefix(head_bytes, {0x45, 0x55, 0x8B, 0xEC})) notes.emplace_back("far frame marked for the stack walker");   // inc bp; push bp; mov bp,sp
    return notes;
}

}  // namespace

// ---- names -----------------------------------------------------------------------------------------------------------------

std::string_view name_of(Shape shape) {
    switch (shape) {
        case Shape::ImportThunk: return "import thunk";
        case Shape::JumpThunk: return "jump thunk";
        case Shape::Empty: return "empty";
        case Shape::Constant: return "constant";
        case Shape::Leaf: return "leaf";
        case Shape::Calls: return "calls";
        case Shape::NotCode: return "not code";
    }
    return "";
}

std::string_view name_of(ResultKind kind) {
    switch (kind) {
        case ResultKind::None: return "none";
        case ResultKind::Value: return "value";
        case ResultKind::Flag: return "flag";
        case ResultKind::Float: return "float";
        case ResultKind::Wide: return "wide";
    }
    return "";
}

// ---- the pass --------------------------------------------------------------------------------------------------------------------

std::optional<std::int64_t> stack_delta(const Instruction& ins) {
    const std::string& mn = ins.mnemonic;
    const auto& ops = ins.operands;
    if (mn == "push") return ops.empty() ? 4 : ops[0].size;
    if (mn == "pop") return -(ops.empty() ? 4 : ops[0].size);
    if ((mn == "add" || mn == "sub") && is_esp_immediate(ins)) {
        const std::int64_t n = sign_extended(ops[1].value, ops[1].size);
        return mn == "sub" ? n : -n;
    }
    if (!ins.writes.contains("esp")) return 0;
    return std::nullopt;
}

namespace {

// A function that runs on into the next one, with that one's code: it takes what the next takes, but for what it sets itself, and ends as that ends. (NOTEPAD's
// 404419, `mov ax, [405080]` in front of a comparison of AX and CL: as a function of no arguments it lost the character, and Find found nothing.) Not behind a
// call: what does not come back from one is followed by whatever function is next.
std::optional<Function> run_on(Image& image, Va start) {
    const auto on = [&](const Function& fn) -> std::optional<Va> {
        if (fn.insns.empty()) return std::nullopt;
        const Instruction& last = fn.insns.back();
        if ((last.flow != Flow::None && last.flow != Flow::CondJump) || last.mnemonic == "hlt" || last.mnemonic == "int3" || last.mnemonic == "ud2" || last.mnemonic == "nop") return std::nullopt;
        const Va next = last.addr + last.size;
        return next != fn.start && image.is_function(next) ? std::optional<Va>(next) : std::nullopt;
    };
    std::optional<Va> next = on(image.function(start));
    if (!next) return std::nullopt;
    Function out = image.function(start);
    for (int n = 0; next && n < 4; ++n) {
        const Function& more = image.function(*next);
        out.insns.insert(out.insns.end(), more.insns.begin(), more.insns.end());
        out.tables.insert(out.tables.end(), more.tables.begin(), more.tables.end());
        out.end = more.end;
        next = on(more);
    }
    return out;
}

}  // namespace

std::int64_t removed_on_return(const Function& fn) {
    std::optional<std::int64_t> bytes;
    for (const Instruction& ins : fn.insns) {
        if (ins.flow != Flow::Return) continue;
        const std::int64_t here = ins.operands.empty() ? 0 : static_cast<std::int64_t>(ins.operands[0].value);
        if (bytes && *bytes != here) return 0;
        bytes = here;
    }
    return bytes.value_or(0);
}

std::map<Va, std::size_t> pushes_after_calls(const Function& fn) {
    const std::vector<Instruction>& code = fn.insns;
    std::set<Va> entered;
    for (const Instruction& ins : code)
        if ((ins.flow == Flow::Jump || ins.flow == Flow::CondJump) && ins.target) entered.insert(*ins.target);
    for (const JumpTable& table : fn.tables) entered.insert(table.targets.begin(), table.targets.end());
    std::map<Va, std::size_t> out;
    std::set<Va> unlike;
    for (std::size_t i = 0; i < code.size(); ++i) {
        if (code[i].flow != Flow::Call) continue;
        const bool slot = !code[i].target && code[i].operands.size() == 1 && is_memory(code[i].operands[0]) && code[i].operands[0].base.empty() && code[i].operands[0].index.empty();
        if (!code[i].target && !slot) continue;
        const Va called = code[i].target ? *code[i].target : code[i].operands[0].value;
        std::size_t pushed = 0, k = i + 1;
        while (k < code.size() && code[k].flow == Flow::None && !entered.contains(code[k].addr) && code[k - 1].addr + code[k - 1].size == code[k].addr) pushed += code[k++].mnemonic == "push";
        const bool straight = k < code.size() && code[k].flow == Flow::Call && !entered.contains(code[k].addr);
        const auto [at, fresh] = out.try_emplace(called, pushed);
        if (!straight || (!fresh && at->second != pushed)) unlike.insert(called);
    }
    for (const Va called : unlike) out.erase(called);
    return out;
}

// Visual C++ without optimisation saves EBX, ESI and EDI whether the function uses them or not.
static bool saves_unused(const Function& fn) {
    const std::vector<Instruction>& code = fn.insns;
    const auto pushes = [&](std::size_t k, std::string_view reg) { return code[k].mnemonic == "push" && code[k].operands.size() == 1 && is_register(code[k].operands[0]) && code[k].operands[0].reg == reg; };
    std::size_t at = 0;
    while (at + 2 < code.size() && at < 12 && !(pushes(at, "ebx") && pushes(at + 1, "esi") && pushes(at + 2, "edi"))) ++at;
    if (at + 2 >= code.size() || at >= 12) return false;
    // (one it does not use: EBX alone is where it keeps the left side of a comparison while it calls a function for the right)
    bool first = false, others = false;
    for (std::size_t k = 0; k < code.size(); ++k) {
        if ((k >= at && k < at + 3) || code[k].mnemonic == "pop" || code[k].flow == Flow::Call) continue;
        const auto uses = [&](const char* reg) { return code[k].reads.contains(reg) || code[k].writes.contains(reg); };
        first = first || uses("ebx");
        others = others || uses("esi") || uses("edi");
    }
    return !first || !others;
}

std::set<Va> kept_after_calls(const Function& fn) {
    const std::vector<Instruction>& code = fn.insns;
    if (!saves_unused(fn)) return {};
    std::set<Va> kept, others;
    for (std::size_t i = 0; i + 1 < code.size(); ++i) {
        if (code[i].flow != Flow::Call) continue;
        const bool slot = !code[i].target && code[i].operands.size() == 1 && is_memory(code[i].operands[0]) && code[i].operands[0].base.empty() && code[i].operands[0].index.empty();
        if (!code[i].target && !slot) continue;
        std::size_t k = i + 1;
        if (code[k].mnemonic == "add" && is_register(code[k].operands[0]) && code[k].operands[0].reg == "esp" && k + 1 < code.size()) ++k;
        const bool stored = code[k].mnemonic == "mov" && code[k].operands.size() == 2 && is_memory(code[k].operands[0]) && code[k].operands[0].base == "ebp" && code[k].operands[0].index.empty() &&
                            is_register(code[k].operands[1]) && code[k].operands[1].reg == "eax";
        (stored ? kept : others).insert(code[i].target ? *code[i].target : code[i].operands[0].value);
    }
    for (const Va v : others) kept.erase(v);
    return kept;
}

std::vector<FrameStore> frame_stores(const Function& fn) {
    const std::vector<Instruction>& code = fn.insns;
    if (!saves_unused(fn)) return {};
    std::set<Va> entered;
    for (const Instruction& ins : code)
        if ((ins.flow == Flow::Jump || ins.flow == Flow::CondJump) && ins.target) entered.insert(*ins.target);
    for (const JumpTable& table : fn.tables) entered.insert(table.targets.begin(), table.targets.end());
    std::vector<FrameStore> out;
    Va since = 0;
    bool called = false, object = false;
    for (const Instruction& ins : code) {
        if (since == 0 || entered.contains(ins.addr)) since = ins.addr;
        if (ins.flow == Flow::Call) {
            since = ins.addr;
            called = true;
        } else if (ins.flow != Flow::None) {
            since = 0;
        } else if (ins.mnemonic == "mov" && ins.operands.size() == 2 && is_memory(ins.operands[0]) && ins.operands[0].base == "ebp" && ins.operands[0].index.empty() &&
                   static_cast<std::int32_t>(ins.operands[0].value) < 0) {
            const bool first = !called && !object && is_register(ins.operands[1]) && ins.operands[1].reg == "ecx" && std::ranges::none_of(code, [&](const Instruction& x) { return x.addr < ins.addr && x.writes.contains("ecx"); });
            out.push_back({since, ins.addr, static_cast<std::int32_t>(ins.operands[0].value), first});
            object = object || first;
            since = 0;
        }
    }
    return out;
}

std::vector<PairHandedOn> pairs_handed_on(const Function& fn) {
    const std::vector<Instruction>& code = fn.insns;
    if (!saves_unused(fn)) return {};
    const auto loads = [&](std::size_t k) { return code[k].mnemonic == "mov" && code[k].operands.size() == 2 && is_register(code[k].operands[0]) && is_memory(code[k].operands[1]) && code[k].operands[1].size == 4; };
    const auto pushes = [&](std::size_t k, const std::string& reg) { return code[k].mnemonic == "push" && code[k].operands.size() == 1 && is_register(code[k].operands[0]) && code[k].operands[0].reg == reg; };
    std::vector<PairHandedOn> out;
    for (std::size_t i = 0; i + 4 < code.size(); ++i) {
        if (!loads(i) || !loads(i + 1)) continue;
        const Operand &a = code[i].operands[1], &b = code[i + 1].operands[1];
        if (a.base != b.base || a.index != b.index || a.scale != b.scale || a.seg != b.seg || static_cast<std::uint32_t>(b.value) != static_cast<std::uint32_t>(a.value) + 4) continue;
        if (!pushes(i + 2, code[i + 1].operands[0].reg) || !pushes(i + 3, code[i].operands[0].reg)) continue;
        PairHandedOn p;
        std::size_t k = i + 4;
        for (; k < code.size() && code[k].flow == Flow::None; ++k) p.before += code[k].mnemonic == "push";
        if (k == code.size() || code[k].flow != Flow::Call) continue;
        const bool slot = !code[k].target && code[k].operands.size() == 1 && is_memory(code[k].operands[0]) && code[k].operands[0].base.empty() && code[k].operands[0].index.empty();
        if (!code[k].target && !slot) continue;
        p.called = code[k].target ? *code[k].target : code[k].operands[0].value;
        // (`POINT p = point; f(p);`: two loads, two stores, and the variable used by nothing but this)
        const auto half = [&](const Operand& o) -> int {   // (which half of it an operand is, 0 none)
            if (!is_memory(o) || o.base != "ebp" || !o.index.empty()) return 0;
            const std::int64_t off = static_cast<std::int64_t>(static_cast<std::int32_t>(o.value)) - static_cast<std::int32_t>(a.value);
            return off < 0 || off >= 8 ? 0 : off < 4 ? 1 : 2;
        };
        if (a.base == "ebp" && a.index.empty() && static_cast<std::int32_t>(a.value) < 0) {
            std::size_t stored = 0, uses = 0;
            for (std::size_t j = 0; j < code.size(); ++j)
                for (std::size_t o = 0; o < code[j].operands.size(); ++o)
                    if (half(code[j].operands[o]) != 0) {
                        ++uses;
                        if (o == 0 && half(code[j].operands[0]) == 1) stored = j;
                    }
            const auto stores = [&](std::size_t j, std::size_t load) {
                return code[j].mnemonic == "mov" && code[j].operands.size() == 2 && code[j].operands[0].size == 4 && is_register(code[j].operands[1]) && code[j].operands[1].reg == code[load].operands[0].reg;
            };
            if (uses == 4 && stored >= 2 && stored + 1 < i && loads(stored - 2) && loads(stored - 1) && stores(stored, stored - 2) && half(code[stored + 1].operands.empty() ? Operand{} : code[stored + 1].operands[0]) == 2 &&
                stores(stored + 1, stored - 1)) {
                const Operand &x = code[stored - 2].operands[1], &y = code[stored - 1].operands[1];
                if (x.base == y.base && x.index == y.index && x.scale == y.scale && static_cast<std::uint32_t>(y.value) == static_cast<std::uint32_t>(x.value) + 4) p.copied = code[stored].addr;
            }
        }
        out.push_back(p);
    }
    return out;
}

std::vector<std::pair<Va, Va>> held_results(const Function& fn) {
    const std::vector<Instruction>& code = fn.insns;
    if (!saves_unused(fn)) return {};
    std::vector<std::pair<Va, Va>> out;
    for (std::size_t i = 0; i + 2 < code.size(); ++i) {
        if (code[i].flow != Flow::Call) continue;
        std::size_t k = i + 1;
        if (code[k].mnemonic == "add" && is_register(code[k].operands[0]) && code[k].operands[0].reg == "esp") ++k;
        if (code[k].mnemonic == "mov" && code[k].operands.size() == 2 && is_register(code[k].operands[0]) && code[k].operands[0].reg == "ebx" && is_register(code[k].operands[1]) && code[k].operands[1].reg == "eax")
            out.emplace_back(code[i].addr, code[k].addr);
    }
    return out;
}

std::optional<ReturnedChoice> returned_choice(const Function& fn) {
    const std::vector<Instruction>& code = fn.insns;
    if (!saves_unused(fn)) return std::nullopt;
    const auto to_next = [&](std::size_t k) { return code[k].flow == Flow::Jump && code[k].target == code[k].addr + code[k].size; };
    const auto value = [&](std::size_t k) { return code[k].operands.size() == 2 && is_register(code[k].operands[0]) && code[k].operands[0].reg == "eax" && code[k].writes.contains("eax"); };
    for (std::size_t last = 3; last + 1 < code.size(); ++last) {
        if (!to_next(last) || code[last + 1].mnemonic != "pop" || !value(last - 1)) continue;
        for (std::size_t k = 1; k + 1 < last; ++k) {
            if (code[k].flow != Flow::Jump || code[k].target != code[last].addr || !value(k - 1)) continue;
            const Instruction& v = code[k - 1];
            ReturnedChoice out;
            if (v.mnemonic == "mov" && is_immediate(v.operands[1])) out.first = static_cast<std::int32_t>(v.operands[1].value);
            if (v.mnemonic == "xor" && is_register(v.operands[1]) && v.operands[1].reg == "eax") out.first = 0;
            return out;
        }
    }
    return std::nullopt;
}

int frame_group(std::string_view name) {
    std::uint32_t h = 0;
    for (const char c : name) h = h * 4 + (h >> 7) + static_cast<unsigned char>(c);
    return static_cast<int>(h % 16);
}

std::vector<InlinedEnd> inlined_ends(const Function& fn) {
    const std::vector<Instruction>& code = fn.insns;
    if (!saves_unused(fn)) return {};
    std::set<Va> ends;   // (the ways out: `return x;` jumps there)
    for (std::size_t r = 0; r < code.size(); ++r) {
        if (code[r].flow != Flow::Return) continue;
        std::size_t k = r;
        while (k > 0 && (code[k - 1].mnemonic == "pop" || code[k - 1].mnemonic == "leave" || (code[k - 1].mnemonic == "mov" && code[k - 1].text.find("fs:") != std::string::npos) ||
                         (k < r && code[k - 1].mnemonic == "mov" && code[k].text.find("fs:") != std::string::npos)))
            --k;
        ends.insert(code[k].addr);
    }
    std::vector<InlinedEnd> out;
    for (std::size_t k = 0; k + 1 < code.size(); ++k) {
        if (code[k].flow != Flow::Jump || code[k].target != code[k].addr + code[k].size || code[k + 1].addr != *code[k].target || ends.contains(*code[k].target)) continue;
        InlinedEnd& e = out.emplace_back();
        e.at = code[k].addr;
        // (a jump to what comes after it: it is in a branch that the others go round)
        const bool passed = std::ranges::any_of(code, [&](const Instruction& ins) { return &ins != &code[k] && (ins.flow == Flow::Jump || ins.flow == Flow::CondJump) && ins.target == code[k + 1].addr; });
        e.last = !passed && code[k + 1].flow == Flow::Jump && code[k + 1].target == code[k + 1].addr + code[k + 1].size && ends.contains(*code[k + 1].target);
        for (std::size_t j = 0; j < code.size(); ++j)
            if ((code[j].flow == Flow::Jump || code[j].flow == Flow::CondJump) && code[j].target == e.at && code[j].addr + code[j].size != e.at) e.from.push_back(code[j].addr);
    }
    return out;
}

// Where the way out of a function without an exception frame begins, if it has one alone.
static std::optional<std::size_t> way_out(const Function& fn) {
    const std::vector<Instruction>& code = fn.insns;
    std::optional<std::size_t> end;
    for (std::size_t r = 0; r < code.size(); ++r) {
        if (code[r].flow != Flow::Return) continue;
        if (end) return std::nullopt;
        std::size_t k = r;
        while (k > 0 && code[k - 1].addr + code[k - 1].size == code[k].addr && (code[k - 1].mnemonic == "pop" || code[k - 1].mnemonic == "leave")) --k;
        end = k;
    }
    return end;
}

std::vector<Goto> gotos(const Image& image, const Function& fn) {
    const std::vector<Instruction>& code = fn.insns;
    const auto end = saves_unused(fn) ? way_out(fn) : std::nullopt;
    if (!end) return {};
    const auto follows = [&](std::size_t k) { return k > 0 && code[k - 1].addr + code[k - 1].size == code[k].addr; };
    std::size_t own = *end;   // (the jumps just before the way out)
    while (follows(own) && code[own - 1].flow == Flow::Jump) --own;
    std::map<Va, std::size_t> comes;   // how many jumps go there
    for (const Instruction& ins : code)
        if ((ins.flow == Flow::Jump || ins.flow == Flow::CondJump) && ins.target) ++comes[*ins.target];
    for (const JumpTable& table : fn.tables)
        for (const Va t : table.targets) ++comes[t];
    constexpr int kJump = 5;   // (the bytes of `jmp` with a distance of four)
    std::vector<Goto> out;
    for (std::size_t g = 0; g < own; ++g) {
        if (code[g].flow != Flow::Jump || !code[g].target || code[g].size != kJump) continue;
        const Va after = code[g].addr + kJump;
        if (code[g].target == code[*end].addr && follows(g) && code[g - 1].flow == Flow::CondJump && code[g - 1].target == after && code[g + 1].addr == after) {
            Goto& j = out.emplace_back();
            j.at = code[g].addr;
            j.label = j.next = code[*end].addr;
            j.chosen = j.leaves = true;
            continue;
        }
        std::size_t t = own;
        while (t < *end && code[t].addr != *code[g].target) ++t;
        if (t == *end || !code[t].target || comes[code[t].addr] != 1 || (follows(t) && code[t - 1].flow != Flow::Jump)) continue;
        if (g + 1 < code.size() && code[g + 1].addr < after + kJump) continue;   // (something comes to the place after it: no jump nothing reaches)
        const Bytes left = image.read(after, 1);
        const auto distance = image.u32(after + 1);
        if (left.size() != 1 || static_cast<std::uint8_t>(left[0]) != 0xE9 || !distance) continue;
        Goto& j = out.emplace_back();
        j.at = code[g].addr;
        j.next = after + kJump + static_cast<Va>(static_cast<std::int32_t>(*distance));
        j.label = *code[t].target;
        if (follows(g) && code[g - 1].flow == Flow::CondJump && code[g - 1].target) {
            j.chosen = *code[g - 1].target == after + kJump;
            // (one more jump nothing reaches: the end of the `if`, round its `else`)
            const auto round = image.u32(after + kJump + 1);
            if (const Bytes more = image.read(after + kJump, 1); *code[g - 1].target == after + 2 * kJump && more.size() == 1 && static_cast<std::uint8_t>(more[0]) == 0xE9 && round) {
                j.chosen = true;
                j.otherwise = after + 2 * kJump + static_cast<Va>(static_cast<std::int32_t>(*round));
            }
        }
    }
    const auto first = std::ranges::find(out, false, &Goto::leaves);
    if (first == out.end()) return out;
    // (the jump nothing reaches goes to the label itself; the other, where nothing but the jump to the way out is after the label, to the way out at once)
    const Va label = first->next, goes = first->label;
    for (const Goto& j : out)
        if (!j.leaves && (j.next != label || j.label != goes)) return {};
    if (goes != label && std::ranges::none_of(code, [&](const Instruction& ins) { return ins.addr == label && ins.flow == Flow::Jump && ins.target == goes; }) && goes != code[*end].addr) return {};
    for (Goto& j : out)
        if (!j.leaves) j.label = label;
    return out;
}

std::set<Va> above_zero(const Function& fn) {
    std::set<Va> out;
    for (std::size_t k = 1; k < fn.insns.size(); ++k) {
        const Instruction &jump = fn.insns[k], &test = fn.insns[k - 1];
        if (jump.flow != Flow::CondJump || (jump.mnemonic != "jbe" && jump.mnemonic != "ja") || test.addr + test.size != jump.addr) continue;
        if (test.mnemonic != "cmp" || test.operands.size() != 2 || test.operands[1].kind != Operand::Kind::Immediate || test.operands[1].value != 0) continue;
        out.insert(test.addr);
        out.insert(jump.addr);
    }
    return out;
}

bool gives_something_back(const Function& fn) {
    const std::vector<Instruction>& code = fn.insns;
    const auto end = saves_unused(fn) ? way_out(fn) : std::nullopt;
    if (!end) return false;
    for (std::size_t k = 1; k < code.size(); ++k) {
        const Instruction& load = code[k - 1];
        if (code[k].flow == Flow::Jump && code[k].target == code[*end].addr && load.addr + load.size == code[k].addr && load.mnemonic == "mov" && load.operands.size() == 2 &&
            is_register(load.operands[0]) && load.operands[0].reg == "eax" && !is_register(load.operands[1]))
            return true;
    }
    return false;
}

std::vector<Returned> returned_variables(const Function& fn) {
    const std::vector<Instruction>& code = fn.insns;
    const auto end = saves_unused(fn) ? way_out(fn) : std::nullopt;
    if (!end) return {};
    const auto follows = [&](std::size_t k) { return k > 0 && code[k - 1].addr + code[k - 1].size == code[k].addr; };
    const auto in_frame = [](const Operand& o) { return is_memory(o) && o.base == "ebp" && o.index.empty(); };
    const auto accumulator = [](const Operand& o) { return is_register(o) && (o.reg == "eax" || o.reg == "ax" || o.reg == "al"); };
    std::vector<Returned> out;
    bool any = false;
    for (std::size_t k = 0; k < code.size(); ++k) {
        if ((code[k].flow != Flow::Jump && code[k].flow != Flow::CondJump) || code[k].target != code[*end].addr) continue;
        out.emplace_back();
        if (code[k].flow != Flow::Jump || k < 2 || !follows(k) || !follows(k - 1)) continue;
        // (an inline function of the source may end between the two: `r = SendMessage(..)`, whose jump to the next place is there -- WB32's 43a090)
        const bool between = k >= 3 && code[k - 2].flow == Flow::Jump && code[k - 2].target == code[k - 1].addr && follows(k - 2);
        const std::size_t put = between ? k - 3 : k - 2;
        const Instruction &load = code[k - 1], &store = code[put];
        if (load.mnemonic != "mov" || store.mnemonic != "mov" || load.operands.size() != 2 || store.operands.size() != 2) continue;
        if (!accumulator(load.operands[0]) || !in_frame(load.operands[1]) || !in_frame(store.operands[0]) || !accumulator(store.operands[1])) continue;
        const Operand& place = load.operands[1];
        if (place.value != store.operands[0].value || place.size != store.operands[0].size || static_cast<std::int32_t>(place.value) >= 0) continue;
        bool alone = true;
        std::optional<std::int64_t> first;
        for (std::size_t j = 0; j < code.size() && alone; ++j) {
            if (j == k - 1 || j == put) continue;
            for (std::size_t o = 0; o < code[j].operands.size(); ++o) {
                const Operand& x = code[j].operands[o];
                if (!is_memory(x) || x.base != "ebp" || (x.index.empty() && x.value != place.value)) continue;
                const bool constant = j < k && o == 0 && !first && x.index.empty() && code[j].mnemonic == "mov" && x.size == place.size && code[j].operands[1].kind == Operand::Kind::Immediate;
                if (constant) first = static_cast<std::int64_t>(code[j].operands[1].value);
                else alone = false;
            }
        }
        if (!alone) continue;
        out.back() = Returned{true, place.size, first};
        any = true;
    }
    return any ? out : std::vector<Returned>{};
}

namespace {

constexpr Va kElsewhere = -1;

// Where the value in a register (EAX or EDX) can come from, before each instruction of a function: 0 stands for the caller's own, a function's start for what a
// call of it left, kElsewhere for what a call of anything else did. A value the function gave it itself is not told, or, with `own`, as ~the address of the
// instruction. A call of one in `keeps` changes nothing.
// `imports`: of these imports the call is told by the address of the import's slot.
std::vector<std::set<Va>> sources_of(const std::string& reg, const Function& fn, const std::unordered_map<Va, std::size_t>& index, const Facts& facts, const std::set<Va>& keeps = {},
                                     bool own = false, const std::set<Va>& imports = {}) {
    std::vector<std::set<Va>> before(fn.insns.size());
    std::vector<bool> reached(fn.insns.size(), false);
    std::vector<std::size_t> work;
    const auto flows = [&](Va to, const std::set<Va>& sources) {
        const auto at = index.find(to);
        if (at == index.end()) return;
        const std::size_t had = before[at->second].size();
        before[at->second].insert(sources.begin(), sources.end());
        if (reached[at->second] && before[at->second].size() == had) return;
        reached[at->second] = true;
        work.push_back(at->second);
    };
    flows(fn.start, {0});
    while (!work.empty()) {
        const Instruction& ins = fn.insns[work.back()];
        std::set<Va> sources = before[work.back()];
        work.pop_back();
        if (ins.flow == Flow::Call) {
            const Va place = ins.target ? *ins.target : ins.operands.size() == 1 && is_memory(ins.operands[0]) && ins.operands[0].base.empty() && ins.operands[0].index.empty() ? ins.operands[0].value : 0;
            if (!ins.target || !keeps.contains(*ins.target)) sources = {(ins.target && facts.contains(*ins.target)) || imports.contains(place) ? place : kElsewhere};
        } else if (ins.writes.contains(reg) || (ins.mnemonic.starts_with("pop") && (ins.operands.empty() || (is_register(ins.operands[0]) && fam(ins.operands[0].reg) == reg)))) {
            sources.clear();
            if (own) sources.insert(~ins.addr);
        }
        if (ins.flow == Flow::Return) continue;
        if (ins.target && ins.flow != Flow::Call) flows(*ins.target, sources);
        if (ins.flow == Flow::Jump && !ins.target)
            for (const JumpTable& table : fn.tables)
                if (table.site == ins.addr) {
                    for (const Va to : table.targets) flows(to, sources);
                    if (table.default_target) flows(*table.default_target, sources);
                }
        if (ins.flow != Flow::Jump) flows(ins.addr + ins.size, sources);
    }
    return before;
}

bool has_table(const Function& fn, const Instruction& jump) {
    return std::ranges::any_of(fn.tables, [&](const JumpTable& t) { return t.site == jump.addr; });
}

bool takes_eax(const Fact& fact) { return std::find(fact.reg_args.begin(), fact.reg_args.end(), "eax") != fact.reg_args.end(); }

}  // namespace

std::set<Va> keep_eax(Image& image, const Facts& facts) {
    std::set<Va> out;
    for (const auto& [start, fact] : facts) {
        const std::vector<Instruction>& code = image.function(start).insns;
        std::optional<std::int64_t> saved;   // the depth of the stack with EAX on it
        std::int64_t depth = 0;
        for (std::size_t i = 0; i < code.size(); ++i) {
            const Instruction& ins = code[i];
            if (ins.flow == Flow::Call) {
                const auto to = ins.target ? facts.find(*ins.target) : facts.end();
                if (!saved || to == facts.end() || !to->second.removes) break;
                depth -= *to->second.removes;
                continue;
            }
            const std::optional<std::int64_t> delta = stack_delta(ins);
            if (ins.flow != Flow::None || !delta) break;
            const bool eax = ins.operands.size() == 1 && is_register(ins.operands[0]) && ins.operands[0].reg == "eax";
            if (!saved && eax && ins.mnemonic == "push") {
                saved = depth += 4;
                continue;
            }
            if (!saved && (ins.writes.contains("eax") || ins.reads.contains("eax"))) break;
            if (saved && eax && ins.mnemonic == "pop" && depth == *saved && i + 2 == code.size() && code[i + 1].flow == Flow::Return) {
                out.insert(start);
                break;
            }
            depth += *delta;
            if (saved && depth < *saved) break;
        }
    }
    return out;
}

std::set<Va> give_nothing(Image& image, const Facts& facts, const std::set<Va>& kept) {
    const std::set<Va> keeps = keep_eax(image, facts);
    std::set<Va> used = kept, out;
    // (an address in the file, or in the code: what calls the function there reads what it likes)
    for (const auto& [at, pointer] : image.pointer_list())
        if (pointer.target && facts.contains(*pointer.target)) used.insert(*pointer.target);
    std::map<Va, std::set<Va>> left;   // a function -> what EAX can hold where it returns, or goes on to another
    std::set<Va> shows;                // the functions with a value that is there to be given back: nothing else reads it. And those that go on nobody knows where
    for (const auto& [start, fact] : facts) {
        const Function& fn = image.function(start);
        const std::unordered_map<Va, std::size_t> index = index_of(fn);
        const std::vector<std::set<Va>> sources = sources_of("eax", fn, index, facts, keeps, true);
        std::set<Va> read;   // its own values its code reads
        for (std::size_t i = 0; i < fn.insns.size(); ++i) {
            const Instruction& ins = fn.insns[i];
            if (ins.reads.contains("eax") && !sets_constant(ins)) read.insert(sources[i].begin(), sources[i].end());
            const bool away = (ins.flow == Flow::Jump || ins.flow == Flow::CondJump) && ins.target && !index.contains(*ins.target);
            const bool unknown = ins.flow == Flow::Jump && !ins.target && !has_table(fn, ins);
            const auto to = ins.target ? facts.find(*ins.target) : facts.end();
            const bool given = ins.flow == Flow::Call && to != facts.end() && takes_eax(to->second);
            if (given || away || unknown || (ins.reads.contains("eax") && !sets_constant(ins)))
                for (const Va from : sources[i])
                    if (from > 0) used.insert(from);
            // (and a method's `mov eax, ecx`, which a constructor gives back whoever reads it)
            const bool object = ins.mnemonic == "mov" && ins.operands.size() == 2 && is_register(ins.operands[0]) && ins.operands[0].reg == "eax" && is_register(ins.operands[1]) &&
                                std::ranges::find(fact.reg_args, "ecx") != fact.reg_args.end();
            if (unknown || object || (away && to == facts.end())) shows.insert(start);
            if (ins.flow == Flow::None)
                for (const Operand& o : ins.operands)
                    if (is_immediate(o) && facts.contains(o.value)) used.insert(o.value);
            if (ins.flow == Flow::Return) left[start].insert(sources[i].begin(), sources[i].end());
            if (away && to != facts.end()) left[start].insert(*ins.target);
        }
        if (const auto at = left.find(start); at != left.end()) {
            if (std::ranges::any_of(at->second, [&](Va from) { return from < kElsewhere && !read.contains(from); })) shows.insert(start);
            std::erase_if(at->second, [](Va from) { return from < kElsewhere; });
        } else {
            shows.insert(start);   // (it never returns)
        }
    }
    const auto grow = [&](std::set<Va>& set, const auto& more) {
        for (std::size_t had = set.size() + 1; had != set.size();) {
            had = set.size();
            for (const auto& [start, sources] : left) more(start, sources);
        }
    };
    grow(used, [&](Va start, const std::set<Va>& sources) {
        if (used.contains(start)) used.insert(sources.begin(), sources.end());
    });
    grow(out, [&](Va start, const std::set<Va>& sources) {
        const Fact& fact = facts.at(start);
        if (used.contains(start) || fact.result == ResultKind::Float || fact.result == ResultKind::Wide || takes_eax(fact)) return;
        // (COMCTL32's sub_023C61: `mov eax, [esp + 4] / test byte [eax + 2Ch], 2 / jne the ret`, or what a call of ImageList_... left. It gave back its argument)
        if (!shows.contains(start) || std::ranges::any_of(sources, [&](Va from) { return from == 0 || out.contains(from); })) out.insert(start);
    });
    return out;
}

std::optional<std::string> mathematics_of(const std::function<Bytes(Va, std::int64_t)>& read, Va place) {
    const auto number = [](const Bytes& b, std::size_t at) { return static_cast<Va>(b[at] | (b[at + 1] << 8) | (b[at + 2] << 16) | (static_cast<std::uint32_t>(b[at + 3]) << 24)); };
    Bytes code = read(place, 5);
    if (code.size() < 5 || code[0] != 0xBA) return std::nullopt;   // mov edx, table
    const Bytes table = read(number(code, 1), 14);
    if (table.size() < 14 || table[0] < 3 || table[0] > 5 || (table[13] != 1 && table[13] != 2)) return std::nullopt;
    std::string name;
    for (std::size_t i = 1; i < 13; ++i) {
        const bool letter = (table[i] >= 'a' && table[i] <= 'z') || (i > 1 && table[i] >= '0' && table[i] <= '9');
        if (i <= table[0] ? !letter : table[i] != 0) return std::nullopt;
        if (i <= table[0]) name += static_cast<char>(table[i]);
    }
    Va at = place + 5;
    for (int jumps = 0; jumps < 4; ++jumps) {
        code = read(at, 5);
        if (code.size() == 5 && code[0] == 0xE9) at += 5 + static_cast<std::int32_t>(number(code, 1));
        else if (code.size() >= 2 && code[0] == 0xEB) at += 2 + static_cast<std::int8_t>(code[1]);
        else break;
    }
    // push ebp / mov ebp, esp / add esp, -2A0h / push ebx, and then the numbers: pushed from the caller's stack, or on the coprocessor's already (fstcw)
    code = read(at, 13);
    if (code.size() < 13 || code[0] != 0x55 || code[1] != 0x8B || code[2] != 0xEC || code[3] != 0x81 || code[4] != 0xC4 || code[9] != 0x53) return std::nullopt;
    if (code[10] == 0xFF && code[11] == 0x75) return name;
    if (code[10] == 0xD9 || (code[10] == 0x9B && code[11] == 0xD9)) return "_CI" + name;
    return std::nullopt;
}

std::optional<std::string_view> float_library(std::string_view name) {
    static const std::map<std::string_view, std::string_view> kLibrary = {
        {"acos", "8f\t8f"}, {"asin", "8f\t8f"}, {"atan", "8f\t8f"}, {"atan2", "8f\t8f,8f"}, {"atof", "8f\t4"}, {"ceil", "8f\t8f"}, {"cos", "8f\t8f"}, {"cosh", "8f\t8f"},
        {"difftime", "8f\t4,4"}, {"exp", "8f\t8f"}, {"fabs", "8f\t8f"}, {"floor", "8f\t8f"}, {"fmod", "8f\t8f,8f"}, {"frexp", "8f\t8f,4"}, {"ldexp", "8f\t8f,4"}, {"log", "8f\t8f"},
        {"log10", "8f\t8f"}, {"modf", "8f\t8f,4"}, {"pow", "8f\t8f,8f"}, {"sin", "8f\t8f"}, {"sinh", "8f\t8f"}, {"sqrt", "8f\t8f"}, {"strtod", "8f\t4,4"}, {"tan", "8f\t8f"},
        {"tanh", "8f\t8f"}, {"wcstod", "8f\t4,4"}};
    const auto found = kLibrary.find(name);
    return found == kLibrary.end() ? std::nullopt : std::optional(found->second);
}

bool gives_eight_bytes(std::string_view name) {
    static constexpr std::string_view kNames[] = {
        "ExInterlockedAddLargeInteger", "ExInterlockedCompareExchange64", "ExInterlockedExchangeAddLargeInteger", "ExpInterlockedCompareExchange64", "ExpInterlockedExchangeAddLargeInteger",
        "IoMapTransfer", "KeQueryPerformanceCounter", "MmGetPhysicalAddress", "RtlConvertLongToLargeInteger", "RtlConvertUlongToLargeInteger", "RtlEnlargedIntegerMultiply",
        "RtlEnlargedUnsignedMultiply", "RtlExtendedIntegerMultiply", "RtlExtendedLargeIntegerDivide", "RtlExtendedMagicDivide", "RtlLargeIntegerAdd", "RtlLargeIntegerArithmeticShift",
        "RtlLargeIntegerDivide", "RtlLargeIntegerNegate", "RtlLargeIntegerShiftLeft", "RtlLargeIntegerShiftRight", "RtlLargeIntegerSubtract", "ScsiPortConvertUlongToPhysicalAddress",
        "ScsiPortGetPhysicalAddress", "_atoi64", "_filelengthi64", "_lseeki64", "_telli64", "_wtoi64", "div", "ldiv"};
    return std::ranges::binary_search(kNames, name);
}

std::set<Va> wide_results(Image& image, const Facts& facts) {
    std::set<Va> read, able, imports, out;
    std::map<Va, std::set<Va>> left;   // a function -> the calls whose EDX it can return with
    for (const auto& [start, fact] : facts) {
        const Function& fn = image.function(start);
        for (const Instruction& ins : fn.insns) {
            if (ins.target || (ins.flow != Flow::Call && ins.flow != Flow::Jump)) continue;
            const std::optional<Va> slot = destination(image, ins);
            if (!slot) continue;
            const std::string whole = image.import_name(*slot);
            if (!gives_eight_bytes(std::string_view(whole).substr(whole.find('!') + 1))) continue;   // (with no `!`, from its start)
            imports.insert(*slot);
            if (fn.insns.size() == 1) out.insert(start);   // (its stub: `jmp [import]`)
        }
        if (gives_eight_bytes(fact.name)) out.insert(start);
    }
    able.insert(imports.begin(), imports.end());
    able.insert(out.begin(), out.end());
    const std::set<Va> known_to = able;
    for (const auto& [start, fact] : facts) {
        const Function& fn = image.function(start);
        const std::unordered_map<Va, std::size_t> index = index_of(fn);
        const std::vector<std::set<Va>> sources = sources_of("edx", fn, index, facts, {}, false, imports);
        bool returns = false, known = true;
        for (std::size_t i = 0; i < fn.insns.size(); ++i) {
            const Instruction& ins = fn.insns[i];
            const bool whole = std::ranges::any_of(ins.operands, [](const Operand& o) { return is_memory(o) ? o.base == "edx" || o.index == "edx" : is_register(o) && o.reg == "edx"; });
            if (whole && ins.reads.contains("edx") && !sets_constant(ins)) read.insert(sources[i].begin(), sources[i].end());
            if (ins.flow == Flow::Return) {
                returns = true;
                left[start].insert(sources[i].begin(), sources[i].end());
            } else if (ins.flow == Flow::Jump || ins.flow == Flow::CondJump) {
                known = known && (ins.target ? index.contains(*ins.target) : has_table(fn, ins));
            }
        }
        if (returns && known && fact.result != ResultKind::Float) able.insert(start);
    }
    for (std::size_t had = able.size() + 1; had != able.size();) {
        had = able.size();
        std::erase_if(able, [&](Va start) { return !known_to.contains(start) && !std::ranges::all_of(left[start], [&](Va from) { return able.contains(from); }); });
    }
    for (std::vector<Va> work(read.begin(), read.end()); !work.empty();) {
        const Va start = work.back();
        work.pop_back();
        if (able.contains(start) && out.insert(start).second) work.insert(work.end(), left[start].begin(), left[start].end());
    }
    std::erase_if(out, [&](Va start) { return !facts.contains(start); });   // (the imports)
    return out;
}

bool gives_nothing_back(const Function& fn) {
    const std::vector<Instruction>& code = fn.insns;
    // (optimised, `mov eax, fs:[0]` of an exception frame comes before `push ebp / mov ebp, esp`)
    const std::size_t top = !code.empty() && code[0].mnemonic == "mov" && code[0].operands.size() == 2 && is_memory(code[0].operands[1]) && code[0].operands[1].seg == "fs" ? 1 : 0;
    if (code.size() < top + 4 || code[top].mnemonic != "push" || code[top + 1].mnemonic != "mov" || code[top + 1].operands.size() != 2 || !is_register(code[top + 1].operands[0]) ||
        code[top + 1].operands[0].reg != "ebp")
        return false;
    std::set<Va> entered;
    for (const Instruction& ins : code)
        if ((ins.flow == Flow::Jump || ins.flow == Flow::CondJump) && ins.target) entered.insert(*ins.target);
    for (const JumpTable& table : fn.tables) entered.insert(table.targets.begin(), table.targets.end());
    const auto follows = [&](std::size_t k) { return k > 0 && code[k - 1].addr + code[k - 1].size == code[k].addr; };
    const auto to_register = [](const Instruction& ins) { return ins.mnemonic == "mov" && ins.operands.size() == 2 && is_register(ins.operands[0]) && is_memory(ins.operands[1]); };
    bool nothing = false;
    for (std::size_t r = 0; r < code.size(); ++r) {
        if (code[r].flow != Flow::Return) continue;
        std::size_t end = r;   // (where the way out begins)
        bool chain_in_eax = false, over = false;
        while (follows(end)) {
            const Instruction& ins = code[end - 1];
            const bool chain = ins.mnemonic == "mov" && ins.operands.size() == 2 && is_memory(ins.operands[0]) && ins.operands[0].seg == "fs" && is_register(ins.operands[1]);
            const bool loads_chain = to_register(ins) && is_memory(code[end].operands.empty() ? Operand{} : code[end].operands[0]) && code[end].operands[0].seg == "fs";
            const bool frame = ins.mnemonic == "mov" && ins.operands.size() == 2 && is_register(ins.operands[0]) && ins.operands[0].reg == "esp";   // (mov esp, ebp)
            if (ins.mnemonic != "pop" && ins.mnemonic != "leave" && !frame && !chain && !loads_chain) break;
            if (chain && ins.operands[1].reg == "eax" && !over) chain_in_eax = true;
            over = over || (ins.writes.contains("eax") && !loads_chain);
            --end;
        }
        if (chain_in_eax) {
            nothing = true;
            continue;
        }
        if (end < r && follows(end) && code[end - 1].flow != Flow::Jump && saves_unused(fn)) {   // (without optimisation, and the code runs into the end: `return x;` jumps there)
            nothing = true;
            continue;
        }
        if (!follows(end) || code[end - 1].flow != Flow::Jump || code[end - 1].target != code[end].addr) return false;   // (optimised: no jump to the next place)
        bool without = false;
        for (std::size_t k = 0; k < code.size(); ++k) {
            if ((code[k].flow != Flow::Jump && code[k].flow != Flow::CondJump) || code[k].target != code[end].addr) continue;
            if (code[k].flow == Flow::CondJump) {
                without = true;
                continue;
            }
            if (entered.contains(code[k].addr)) {   // (`return c ? a : b;` comes there from a, which was put in EAX; an inline function that gives nothing back, from the place before)
                for (std::size_t j = 1; j < code.size(); ++j) {
                    if ((code[j].flow != Flow::Jump && code[j].flow != Flow::CondJump) || code[j].target != code[k].addr) continue;
                    const bool value = code[j].flow == Flow::Jump && follows(j) && (code[j - 1].writes.contains("eax") || code[j - 1].writes.contains("edx") || code[j - 1].mnemonic.starts_with("f"));
                    if (!value || (j + 1 == k && code[j - 1].flow == Flow::Call)) without = true;
                    else if (code[j - 1].flow != Flow::Call) return false;
                }
                continue;
            }
            std::size_t before = k;
            while (follows(before) && code[before - 1].mnemonic == "add" && is_register(code[before - 1].operands[0]) && code[before - 1].operands[0].reg == "esp") --before;
            if (!follows(before)) continue;
            const Instruction& last = code[before - 1];
            if (last.flow == Flow::Call) continue;   // (`return f();`, or a call alone: it does not say)
            if (last.writes.contains("eax") || last.writes.contains("edx") || last.mnemonic.starts_with("f")) return false;
            without = true;
        }
        if (!without) return false;
        nothing = true;
    }
    return nothing;
}

Facts functions(Image& image, const call_graph::Graph& graph) {
    const std::int64_t word = image.bits() == 32 ? 4 : 2;
    // what callers do with the result, what they remove after the call, what they load before it
    std::unordered_map<Va, std::pair<std::int64_t, std::int64_t>> uses;   // callee -> (callers that use the result, callers that ignore it)
    std::unordered_map<Va, std::map<std::int64_t, std::int64_t>> cleanup; // callee -> bytes removed after a call -> how many callers
    std::unordered_map<Va, Loads> loads;
    std::unordered_map<Va, std::unordered_map<Va, std::size_t>> indexes;
    for (const Va f : image.functions()) {
        const Function& fn = image.function(f);
        auto& index = indexes[f] = index_of(fn);
        const auto calls = graph.calls.find(f);
        if (calls == graph.calls.end()) continue;
        for (const call_graph::Call& call : calls->second) {
            if (call.kind != call_graph::CallKind::Call || !call.destination) continue;
            const Va callee = *call.destination;
            const std::size_t i = index.at(call.site);
            auto& tally = uses[callee];
            for (std::size_t k = i + 1; k < fn.insns.size() && k < i + kUseLookAhead; ++k) {
                const Instruction& after = fn.insns[k];
                if (after.reads.contains("eax") && !sets_constant(after) && after.flow != Flow::Return) {
                    ++tally.first;
                    break;
                }
                if (after.writes.contains("eax") || after.flow == Flow::Call) {
                    ++tally.second;
                    break;
                }
                if (after.flow != Flow::None) break;
            }
            std::size_t j = i + 1;
            std::int64_t removed = 0;
            while (j < fn.insns.size()) {
                const Instruction& after = fn.insns[j];
                if (after.mnemonic == "add" && is_esp_immediate(after)) {
                    removed += sign_extended(after.operands[1].value, after.operands[1].size);
                } else if (after.mnemonic == "pop" && !after.operands.empty() && is_register(after.operands[0]) &&
                           (fam(after.operands[0].reg) == "ecx" || fam(after.operands[0].reg) == "ebx") && removed < 2 * word) {
                    removed += word;
                    ++j;
                    continue;
                }
                break;
            }
            ++cleanup[callee][removed];
            if (image.bits() == 32) {
                bool ecx = false, edx = false;
                for (std::size_t k = i; k > (i >= 3 ? i - 3 : 0);) {
                    --k;
                    const Instruction& before = fn.insns[k];
                    if (before.flow != Flow::None) break;
                    if (before.writes.contains("ecx")) ecx = true;
                    if (before.writes.contains("edx")) edx = true;
                }
                Loads& l = loads[callee];
                ++l.sites;
                l.ecx += ecx;
                l.edx += edx;
            }
        }
    }

    const Clobbers clobbers = scratch_clobbers(image);
    std::map<Va, Function> joined;
    if (image.bits() == 32)
        for (const Va start : std::vector<Va>(image.functions()))
            if (std::optional<Function> whole = run_on(image, start)) indexes[start] = index_of(joined.emplace(start, std::move(*whole)).first->second);
    const auto code_of = [&](Va start) -> const Function& {
        const auto it = joined.find(start);
        return it != joined.end() ? it->second : image.function(start);
    };
    // the functions that take ECX, or ECX and EDX: those that read it, then those that pass it on to one that does, until no more are found
    Takers takers;
    Removes removes;
    std::map<Va, std::int64_t> leaves_with;   // function -> what every `ret` of it removes, 0 as well
    if (image.bits() == 32) {
        for (const Va start : std::vector<Va>(image.functions())) {
            std::vector<std::int64_t> pops;
            std::vector<ReturnKind> returns;
            returns_of(code_of(start), pops, returns);
            leave_out_handlers(code_of(start), pops);
            if (!pops.empty() && pops[0] > 0 && std::ranges::all_of(pops, [&](std::int64_t n) { return n == pops[0]; })) removes.emplace(start, pops[0]);
            if (!pops.empty() && std::ranges::all_of(pops, [&](std::int64_t n) { return n == pops[0]; })) leaves_with.emplace(start, pops[0]);
        }
        std::vector<Va> rest;
        const auto takes = [&](Va start, const Takers* known) {   // whether nothing more can be found of it
            const Function& fn = code_of(start);
            const std::set<std::string> inputs = register_inputs(fn, indexes[start], clobbers, known, &removes);
            if (!inputs.contains("ecx")) return false;
            takers.ecx.insert(start);
            // (not in a driver: its assembly hands registers over by rules of its own, and EDX is most often only what was left there: DRWATSON's 4:04D1)
            if (image.kind() == ImageKind::Le || !inputs.contains("edx") || any_edx_does(fn, indexes[start], clobbers)) return false;
            takers.edx.insert(start);
            return true;
        };
        for (const Va start : std::vector<Va>(image.functions()))
            if (!code_of(start).insns.empty() && !takes(start, nullptr)) rest.push_back(start);
        for (int round = 0; round < 4; ++round) {
            std::vector<Va> still;
            const std::size_t before = takers.ecx.size() + takers.edx.size();
            for (const Va start : rest)
                if (!takes(start, &takers)) still.push_back(start);
            rest = std::move(still);
            if (takers.ecx.size() + takers.edx.size() == before) break;
        }
    }
    Facts facts;
    for (const Va start : std::vector<Va>(image.functions())) {
        const Function& fn = code_of(start);
        Fact fact;
        fact.addr = fn.start;
        fact.name = image.function_name(fn.start);
        if (fact.name.empty()) fact.name = std::format("{:x}", fn.start);
        if (fn.insns.empty()) {
            fact.shape = Shape::NotCode;
            facts.emplace(start, std::move(fact));
            continue;
        }
        const auto& index = indexes[start];
        std::vector<std::int64_t> pops;
        std::vector<ReturnKind> returns;
        returns_of(fn, pops, returns);
        if (image.bits() == 32) leave_out_handlers(fn, pops);
        bool far = false;
        if (image.bits() == 16)
            for (const Instruction& ins : fn.insns)
                if (ins.mnemonic == "retf" || ins.mnemonic == "lret") far = true;
        const Frame frame = frame_of(fn);
        const std::int64_t first = image.bits() == 32 ? 2 * word : (far ? 6 : 4);
        fact.arg_slots = argument_slots(fn, frame.framed, first, word);
        std::set<std::string> registers = register_inputs(fn, index, clobbers, image.bits() == 32 ? &takers : nullptr, image.bits() == 32 ? &removes : nullptr);
        std::vector<const Instruction*> real;   // the instructions that are not padding
        for (const Instruction& ins : fn.insns)
            if (ins.mnemonic != "nop" && ins.mnemonic != "int3") real.push_back(&ins);
        {   // a register pushed at once is a register passed in, when the callers load it
            const auto load = loads.find(fn.start);
            for (std::size_t k = 0; k < real.size() && k < 4; ++k) {
                const Instruction& ins = *real[k];
                if (ins.mnemonic == "push" && !ins.operands.empty() && is_immediate(ins.operands[0])) continue;
                if (ins.mnemonic != "push" || ins.operands.empty() || !is_register(ins.operands[0])) break;
                const std::string r(fam(ins.operands[0].reg));
                if ((r == "ecx" || r == "edx") && load != loads.end() && load->second.sites >= kPushedInputSites &&
                    (r == "ecx" ? load->second.ecx : load->second.edx) * 10 >= load->second.sites * 9)
                    registers.insert(r);
            }
        }
        if (image.bits() == 32 && registers.contains("edx") && any_edx_does(fn, index, clobbers)) {
            registers.erase("edx");
            fact.any_value.push_back("edx");
        }
        if (image.bits() == 32 && any_zero_flag_does(fn)) fact.any_value.push_back("zf");
        for (const std::string& s : frame.saved) registers.erase(s);
        registers.erase("ebp");
        registers.erase("esp");
        fact.reg_args.assign(registers.begin(), registers.end());

        const auto calls = graph.calls.find(fn.start);
        static const std::vector<call_graph::Call> kNoCalls;
        const std::vector<call_graph::Call>& call_list = calls == graph.calls.end() ? kNoCalls : calls->second;
        std::set<std::string> api_set;
        for (const call_graph::Call& c : call_list)
            if (c.destination && image.is_import(*c.destination)) api_set.insert(image.import_name(*c.destination));
        const std::vector<std::string> apis(api_set.begin(), api_set.end());

        // what it is
        const auto only_destination = real.size() == 1 && real[0]->flow == Flow::Jump ? destination(image, *real[0]) : std::nullopt;
        if (only_destination && image.is_import(*only_destination)) {
            fact.shape = Shape::ImportThunk;
            fact.thunk_of = image.import_name(*only_destination);
        } else if (real.size() == 1 && real[0]->flow == Flow::Jump && real[0]->target && !image.function_name(*real[0]->target).empty()) {
            fact.shape = Shape::JumpThunk;
            fact.thunk_of = image.label(*real[0]->target);
        } else if (real.size() == 1 && real[0]->flow == Flow::Return) {
            fact.shape = Shape::Empty;
        } else if (real.empty()) {
            fact.shape = Shape::Empty;
        } else if (real.size() == 2 && real.back()->flow == Flow::Return && !returns.empty() && returns[0].sets == Sets::Constant &&
                   real[0]->flow == Flow::None) {
            fact.shape = Shape::Constant;
            fact.constant = returns[0].value;
        } else {
            const bool any = std::any_of(call_list.begin(), call_list.end(), [](const call_graph::Call& c) {
                return c.kind == call_graph::CallKind::Call || c.kind == call_graph::CallKind::Import || c.kind == call_graph::CallKind::Indirect;
            });
            fact.shape = any ? Shape::Calls : Shape::Leaf;
        }
        std::set<std::string> tails;
        for (const call_graph::Call& c : call_list)
            if (c.kind == call_graph::CallKind::Tail && c.destination) tails.insert(image.label(*c.destination));
        fact.tail_calls.assign(tails.begin(), tails.end());

        // the convention and the arguments
        std::optional<std::int64_t> pop;
        if (!pops.empty()) {   // the most common: ties go to the smaller
            std::map<std::int64_t, std::int64_t> counts;
            for (std::int64_t p : pops) ++counts[p];
            std::int64_t best_count = -1;
            for (const auto& [value, count] : counts)
                if (count > best_count) {
                    best_count = count;
                    pop = value;
                }
        }
        // (but assembly that shares its ends: KERNEL32's BFFAA733, `or ch, ch / jns / jmp BFFA87CA`, goes on to code that writes through the EDI it was handed)
        const auto takes_as_c_does = [&](Va to) {
            const Function& there = code_of(to);
            std::set<std::string> inputs = register_inputs(there, indexes[to], clobbers);
            for (const std::string& saved : frame_of(there).saved) inputs.erase(saved);
            return std::ranges::all_of(inputs, [](const std::string& r) { return r == "ecx" || r == "edx" || r == "ebp" || r == "esp"; });
        };
        // A method whose last act is to jump to another function leaves with that one's `ret` (DIGSIG's ~CFileStream: `mov [ecx], vftable / call CloseFile /
        // jmp NoteObjectDeath`; with no convention its callers gave it no object)
        if (!pop && image.bits() == 32 && registers.contains("ecx")) {
            bool known = true;
            for (const Instruction& ins : fn.insns) {
                if (ins.flow == Flow::Return || (ins.flow == Flow::Jump && !ins.target)) known = false;
                if (ins.flow != Flow::Jump || !ins.target || index.contains(*ins.target)) continue;
                const auto at = leaves_with.find(*ins.target);
                if (at == leaves_with.end() || (pop && *pop != at->second)) known = false;
                else pop = at->second;
                if (known && !takes_as_c_does(*ins.target)) known = false;
            }
            if (!known) pop.reset();
        }
        fact.removes = pop;
        const bool has_ecx = registers.contains("ecx"), has_edx = registers.contains("edx");
        if (image.bits() == 32) {
            const bool others = std::any_of(fact.reg_args.begin(), fact.reg_args.end(), [](const std::string& r) { return r != "ecx" && r != "edx"; });
            // (one that never leaves -- a thread's loop, MPREXE's 502425 -- takes its object in ECX like any other)
            const bool loops = !pop && fact.tail_calls.empty() && std::none_of(fn.insns.begin(), fn.insns.end(), [](const Instruction& ins) { return ins.flow == Flow::Jump && !ins.target; });
            if (!pop && !(loops && has_ecx && !others)) {
                // no return seen: no convention
            } else if (has_ecx && has_edx && !others) {   // (one that reads EAX too takes it as well: a register one, all three named)
                fact.convention = "fastcall";
            } else if (has_ecx && !others) {
                fact.convention = "thiscall";
            } else if (!fact.reg_args.empty()) {
                fact.convention = "register";
            } else {
                fact.convention = *pop != 0 ? "stdcall" : "cdecl";
            }
        } else if (pop) {
            fact.convention = std::string(*pop != 0 ? "pascal" : "cdecl") + (far ? " far" : " near");
        }
        const auto removal = cleanup.find(fn.start);
        static const std::map<std::int64_t, std::int64_t> kNoRemoval;
        const std::map<std::int64_t, std::int64_t>& removals = removal == cleanup.end() ? kNoRemoval : removal->second;
        fact.callers_differ = std::count_if(removals.begin(), removals.end(), [](const auto& r) { return r.first > 0; }) > 1;
        if (pop && *pop != 0) {
            fact.args = floor_div<std::int64_t>(*pop, word);
            fact.arg_source = "return";
        } else if (pop) {   // the callers clean up: what they remove says how many
            std::int64_t best_bytes = 0, best_count = -1;
            for (const auto& [bytes, count] : removals)
                if (bytes > 0 && (count > best_count || (count == best_count && bytes < best_bytes))) {
                    best_count = count;
                    best_bytes = bytes;
                }
            if (best_count >= 0) {
                fact.args = floor_div<std::int64_t>(best_bytes, word);
                fact.arg_source = "callers";
            } else if (!fact.arg_slots.empty()) {
                const auto& [offset, width] = *fact.arg_slots.rbegin();
                fact.args = floor_div<std::int64_t>(offset + std::max(width, word), word);
                fact.arg_source = "frame";
            } else {
                const auto none = removals.find(0);
                const std::int64_t zero = none == removals.end() ? 0 : none->second;
                if (zero >= 2 || fact.shape == Shape::Empty || fact.shape == Shape::Constant) {
                    fact.args = 0;
                    fact.arg_source = removals.empty() ? "shape" : "callers";
                }
            }
        }
        fact.frame = frame.framed;
        fact.locals = frame.local;
        fact.saved = frame.saved;

        // the result
        const auto use = uses.find(fn.start);
        fact.callers_use = use == uses.end() ? 0 : use->second.first;
        fact.callers_ignore = use == uses.end() ? 0 : use->second.second;
        std::size_t constants = 0, sets = 0, explicit_values = 0;
        bool only_flags = true, any_float = false, any_wide = false;
        std::int64_t float_bytes = 4;
        for (const ReturnKind& k : returns) {
            if (k.sets == Sets::Constant) {
                ++constants;
                if (k.value != 0 && k.value != 1) only_flags = false;
            }
            if (k.sets != Sets::Unknown) ++sets;
            if (k.sets != Sets::Unknown && k.sets != Sets::Call) ++explicit_values;
            any_float = any_float || k.flt;
            if (k.flt) float_bytes = std::max(float_bytes, k.float_bytes);
            any_wide = any_wide || k.wide;
        }
        const bool wide_result = image.bits() == 16 && any_wide;
        if (any_float && explicit_values == 0) {
            fact.result = ResultKind::Float;
            fact.float_bytes = float_bytes;
        }
        else if (fact.callers_use != 0) fact.result = wide_result ? ResultKind::Wide : ResultKind::Value;
        else if (fact.callers_ignore >= 2 && explicit_values == 0) fact.result = ResultKind::None;
        else if (!returns.empty() && constants == returns.size() && only_flags) fact.result = ResultKind::Flag;
        else if (sets != 0 && fact.callers_ignore == 0) fact.result = wide_result ? ResultKind::Wide : ResultKind::Value;

        // what the body does
        std::set<std::string> string_ops;
        for (const Instruction& ins : fn.insns) {
            if ((ins.flow == Flow::CondJump || ins.flow == Flow::Jump) && ins.target && fn.start <= *ins.target && *ins.target <= ins.addr) ++fact.loops;
            if (const auto op = string_operation(ins.mnemonic)) string_ops.emplace(*op);
            if (ins.mnemonic[0] == 'f' && ins.mnemonic != "fwait") ++fact.float_instructions;
        }
        fact.string_ops.assign(string_ops.begin(), string_ops.end());
        const auto ebp_slot = [&](const Operand& op) { return is_memory(op) && !op.base.empty() && fam(op.base) == "ebp" && op.value >= first; };
        if (fact.float_instructions != 0 && frame.framed) {
            std::set<std::int64_t> float_slots;
            for (const Instruction& ins : fn.insns) {
                const std::string& mn = ins.mnemonic;
                if (!(mn == "fld" || mn == "fadd" || mn == "fsub" || mn == "fmul" || mn == "fdiv" || mn == "fcomp" || mn == "fcom")) continue;
                for (const Operand& op : ins.operands)
                    if (ebp_slot(op) && (op.size == 4 || op.size == 8)) float_slots.insert(op.value - first);
            }
            fact.float_args.assign(float_slots.begin(), float_slots.end());
        }

        // a function that takes a variable argument list: it takes the address of its last named argument, or its callers
        // remove different amounts, or it hands its arguments to a formatting API
        bool takes_slot = false;
        if (frame.framed)
            for (const Instruction& ins : fn.insns)
                if (ins.operands.size() == 2 && ins.mnemonic == "lea" && ebp_slot(ins.operands[1])) takes_slot = true;
        std::vector<std::int64_t> removed;
        if (pop && *pop == 0)
            for (const auto& [bytes, count] : removals)
                if (bytes > 0) removed.push_back(bytes);
        std::optional<std::int64_t> listed;   // a slot whose address is taken right after the slot before it is read
        if ((frame.framed || image.bits() == 32) && pop && *pop == 0) {
            std::set<std::int64_t> direct, taken;
            if (frame.framed) {
                if (word == 4)
                    for (const auto& [at, width] : slots_before_frame(fn, word)) direct.insert(at);
                for (const Instruction& ins : fn.insns) {
                    if (ins.mnemonic != "lea")
                        for (const Operand& op : ins.operands)
                            if (ebp_slot(op) && op.index.empty()) direct.insert(op.value - first);
                    if (ins.mnemonic == "lea" && ins.operands.size() == 2 && ebp_slot(ins.operands[1]) && ins.operands[1].index.empty())
                        taken.insert(ins.operands[1].value - first);
                }
            } else {   // (sprintf has no frame where the compiler was asked for small code: its slots by ESP, up to the first call or branch)
                std::int64_t depth = 0;
                for (const Instruction& ins : fn.insns) {
                    if (ins.flow != Flow::None) break;
                    for (const Operand& op : ins.operands)
                        if (is_memory(op) && !op.base.empty() && fam(op.base) == "esp" && op.index.empty() && op.value >= depth + word)
                            (ins.mnemonic == "lea" ? taken : direct).insert(op.value - depth - word);
                    const auto delta = stack_delta(ins);
                    if (!delta) break;
                    depth += *delta;
                }
            }
            for (const std::int64_t at : taken) {
                const bool beyond = std::any_of(direct.begin(), direct.end(), [&](std::int64_t d) { return d >= at; });
                if (at >= word && direct.contains(at - word) && !beyond) listed = at;
            }
        }
        const bool va_api = std::any_of(apis.begin(), apis.end(), takes_va_list);
        if ((takes_slot && (va_api || removed.size() >= 2)) || removed.size() >= 3 || (listed && fact.shape == Shape::Calls)) {
            fact.variadic = true;
            if (listed) {
                fact.args = floor_div<std::int64_t>(*listed, word);
                fact.arg_source = "frame (named arguments)";
            } else if (!removed.empty()) {
                const std::int64_t smallest = floor_div<std::int64_t>(removed[0], word);
                const std::int64_t known = fact.args && *fact.args != 0 ? *fact.args : 99;
                fact.args = std::min(smallest, known);
                fact.arg_source = "callers (at least)";
            }
        }
        if (image.bits() == 16) fact.entry = entry_notes(image, fn.start);
        if (const auto by_name = procedure_by_name(fact.name)) fact.procedure = std::string(*by_name);
        else if (const auto by_calls = procedure_by_calls(apis, pop)) fact.procedure = std::string(*by_calls);
        facts.emplace(start, std::move(fact));
    }
    if (image.bits() == 32) give_floats_back(image, facts);
    return facts;
}

ConventionFacts summary(const Facts& facts) {
    ConventionFacts out;
    for (const auto& [start, fact] : facts) {
        ConventionFact c;
        c.convention = fact.convention.value_or(std::string());
        c.procedure = fact.procedure;
        if (fact.removes) c.removes = static_cast<int>(*fact.removes);
        c.frame = fact.frame;
        c.reg_args = fact.reg_args;
        out.emplace(start, std::move(c));
    }
    return out;
}

// ---- as a document -------------------------------------------------------------------------------------------------------------

knowledge::Value to_value(const Fact& f) {
    using knowledge::Value;
    const auto text_list = [](const std::vector<std::string>& items) {
        Value::List list;
        for (const std::string& s : items) list.emplace_back(s);
        return Value(std::move(list));
    };
    Value::Map m;
    m.insert_or_assign("addr", Value(static_cast<std::int64_t>(f.addr)));
    m.insert_or_assign("kind", Value("convention"));
    m.insert_or_assign("name", Value(f.name));
    if (f.shape == Shape::NotCode) {   // nothing else is known of what is not code
        m.insert_or_assign("shape", Value(std::string(name_of(f.shape))));
        m.insert_or_assign("convention", Value());
        m.insert_or_assign("args", Value());
        m.insert_or_assign("arg_source", Value());
        return Value(std::move(m));
    }
    if (f.thunk_of) m.insert_or_assign("thunk_of", Value(*f.thunk_of));   // (what the shape rests on is said before the shape)
    if (f.constant) m.insert_or_assign("constant", Value(*f.constant));
    m.insert_or_assign("shape", Value(std::string(name_of(f.shape))));
    if (!f.tail_calls.empty()) m.insert_or_assign("tail_calls", text_list(f.tail_calls));
    m.insert_or_assign("convention", f.convention ? Value(*f.convention) : Value());
    m.insert_or_assign("reg_args", text_list(f.reg_args));
    m.insert_or_assign("removes", f.removes ? Value(*f.removes) : Value());
    m.insert_or_assign("args", f.args ? Value(*f.args) : Value());
    m.insert_or_assign("arg_source", f.arg_source ? Value(*f.arg_source) : Value());
    if (!f.arg_slots.empty()) {
        Value::Map slots;
        for (const auto& [offset, width] : f.arg_slots) slots.insert_or_assign("+" + std::to_string(offset), Value(width));
        m.insert_or_assign("arg_slots", Value(std::move(slots)));
    }
    m.insert_or_assign("frame", Value(f.frame));
    m.insert_or_assign("locals", Value(f.locals));
    m.insert_or_assign("saved", text_list(f.saved));
    m.insert_or_assign("result", f.result ? Value(std::string(name_of(*f.result))) : Value());
    m.insert_or_assign("result_evidence", Value(Value::Map{{"callers_use", Value(f.callers_use)}, {"callers_ignore", Value(f.callers_ignore)}}));
    if (f.loops != 0) m.insert_or_assign("loops", Value(f.loops));
    if (!f.string_ops.empty()) m.insert_or_assign("string_ops", text_list(f.string_ops));
    if (f.float_instructions != 0) {
        m.insert_or_assign("float_instructions", Value(f.float_instructions));
        if (!f.float_args.empty()) {
            Value::List slots;
            for (std::int64_t s : f.float_args) slots.emplace_back(s);
            m.insert_or_assign("float_args", Value(std::move(slots)));
        }
    }
    if (f.variadic) m.insert_or_assign("variadic", Value(true));
    if (!f.entry.empty()) m.insert_or_assign("entry", text_list(f.entry));
    if (f.procedure) m.insert_or_assign("procedure", Value(*f.procedure));
    return Value(std::move(m));
}

// ---- duplicates and the bridge layer -------------------------------------------------------------------------------------------------

std::string signature(Image& image, const Function& fn) {
    std::string text;
    for (const Instruction& ins : fn.insns) {
        if (!text.empty()) text += '\n';
        if (ins.target && ins.flow != Flow::None) {
            const std::string where = fn.start <= *ins.target && *ins.target < fn.limit ? std::format("+{}", *ins.target - fn.start) : image.label(*ins.target);
            text += ins.mnemonic.str() + " " + where;
        } else {
            text += ins.text;
        }
    }
    return crypto::to_hex(crypto::sha1(as_bytes(text)));
}

std::vector<std::vector<Va>> duplicates(Image& image, std::size_t least) {
    std::vector<std::string> order;   // signatures, in the order first met
    std::unordered_map<std::string, std::vector<Va>> groups;
    for (const Va start : std::vector<Va>(image.functions())) {
        const Function& fn = image.function(start);
        if (fn.insns.size() < least) continue;
        auto [it, fresh] = groups.try_emplace(signature(image, fn));
        if (fresh) order.push_back(it->first);
        it->second.push_back(start);
    }
    std::vector<std::vector<Va>> out;
    for (const std::string& sig : order)
        if (groups[sig].size() > 1) out.push_back(std::move(groups[sig]));
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.front() < b.front(); });
    return out;
}

std::vector<std::string> thunk_layer(const Image& image) {
    // The APIs of the 16/32-bit bridge (the thunk compiler's runtime), upper case.
    static const std::set<std::string> kThunkApis = {
        "THUNKCONNECT32", "THUNKCONNECT16", "C16THKSL01", "C32THKSL01", "THUNKINITLS", "QT_THUNK", "FT_THUNK", "FT_PROLOG",
        "FT_EXIT", "SSONBIGSTACK", "SSCALL", "MAPLS", "UNMAPLS", "MAPSL", "GETVDMPOINTER32W", "ALLOCSLCALLBACK",
        "GETPROCADDRESS32W", "K32THK1632PROLOG", "FT_EXIT0"};
    std::set<std::string> names;
    for (const auto& [va, name] : image.imports()) {
        const std::size_t bang = name.rfind('!');
        const std::string api = text::upper(bang == std::string::npos ? name : name.substr(bang + 1));
        if (kThunkApis.contains(api)) names.insert(api);
    }
    return std::vector<std::string>(names.begin(), names.end());
}

// ---- the report ----------------------------------------------------------------------------------------------------------------------

Report analyse(Image& image, const call_graph::Graph& graph) {
    Report report;
    report.facts = functions(image, graph);
    const auto groups = duplicates(image);
    report.bridge_imports = thunk_layer(image);
    Counts& c = report.counts;
    c.functions = static_cast<std::int64_t>(report.facts.size());
    std::vector<std::pair<std::string, std::int64_t>> by_convention;   // in the order first met
    std::vector<const Fact*> procedures;
    for (const auto& [start, f] : report.facts) {
        const std::string convention = f.convention && !f.convention->empty() ? *f.convention : "unknown";
        auto kind = std::find_if(by_convention.begin(), by_convention.end(), [&](const auto& p) { return p.first == convention; });
        if (kind == by_convention.end()) by_convention.emplace_back(convention, 1);
        else ++kind->second;
        if (f.convention && !f.convention->empty()) ++c.convention_known;
        if (f.removes && *f.removes != 0) ++c.callee_removes_arguments;
        if (f.removes && *f.removes == 0) ++c.caller_removes_arguments;
        if (f.args) ++c.argument_count_known;
        if (f.arg_source == "return") ++c.argument_count_from_return;
        if (f.arg_source == "callers") ++c.argument_count_from_callers;
        if (f.arg_source == "frame") ++c.argument_count_from_frame;
        if (!f.reg_args.empty()) ++c.register_arguments;
        if (f.convention == "thiscall") ++c.this_in_ecx;
        if (f.result) ++c.result_known;
        if (f.result == ResultKind::None) ++c.result_none;
        if (f.shape == Shape::ImportThunk) ++c.import_thunks;
        if (f.shape == Shape::JumpThunk) ++c.jump_thunks;
        if (!f.tail_calls.empty()) ++c.tail_calling;
        if (f.shape == Shape::Empty || f.shape == Shape::Constant) ++c.empty_or_constant;
        if (f.shape == Shape::Leaf) ++c.leaf;
        if (f.loops != 0) ++c.with_loops;
        if (!f.string_ops.empty()) ++c.inline_string_operations;
        if (f.float_instructions != 0) ++c.floating_point;
        if (f.variadic) ++c.variadic;
        if (f.procedure) {
            ++c.system_called_procedures;
            procedures.push_back(&f);
        }
    }
    c.duplicate_groups = static_cast<std::int64_t>(groups.size());
    c.bridge_imports = static_cast<std::int64_t>(report.bridge_imports.size());
    std::size_t largest = 0;
    for (const auto& g : groups) {
        c.duplicate_functions += static_cast<std::int64_t>(g.size());
        largest = std::max(largest, g.size());
        report.duplicates.push_back({g.front(), {}});
        for (const Va f : g) report.duplicates.back().functions.push_back(image.label(f));
    }

    std::stable_sort(by_convention.begin(), by_convention.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    std::vector<std::string> parts;
    for (const auto& [convention, count] : by_convention) parts.push_back(std::format("{} {}", convention, count));
    report.text.push_back("conventions: " + text::join(parts, ", "));
    if (!procedures.empty()) {
        std::vector<std::string> shown;
        for (std::size_t i = 0; i < procedures.size() && i < 12; ++i) shown.push_back(std::format("{} ({})", procedures[i]->name, *procedures[i]->procedure));
        report.text.push_back("system-called procedures: " + text::join(shown, ", "));
    }
    if (!report.bridge_imports.empty()) report.text.push_back("16/32-bit bridge imports: " + text::join(report.bridge_imports, ", "));
    if (!groups.empty()) report.text.push_back(std::format("identical functions: {} groups, largest {} copies", groups.size(), largest));
    return report;
}

std::vector<facts::Row> fact_rows(const Report& report, ImageKind kind) {
    using knowledge::Value;
    std::vector<facts::Row> rows;
    for (const auto& [start, f] : report.facts) rows.push_back({facts::key(kind, f.addr), "convention", to_value(f)});
    for (const DuplicatesFact& d : report.duplicates) {
        Value::List names;
        for (const std::string& n : d.functions) names.emplace_back(n);
        rows.push_back({facts::key(kind, d.addr), "duplicates",
                        Value(Value::Map{{"addr", Value(static_cast<std::int64_t>(d.addr))}, {"kind", Value("duplicates")}, {"functions", Value(std::move(names))}})});
    }
    if (!report.bridge_imports.empty()) {
        Value::List names;
        for (const std::string& n : report.bridge_imports) names.emplace_back(n);
        rows.push_back({"", "thunk_layer", Value(Value::Map{{"addr", Value()}, {"kind", Value("thunk_layer")}, {"imports", Value(std::move(names))}})});
    }
    return rows;
}

}  // namespace cb::analyze::conventions
