// cb-unity: alone
// verify/lanes/win32_records.cpp -- what a function of a 32-bit module put into the records and texts of its own frame whose address it hands on (see
// win32_internal.hpp).
//
// A call's argument that is an address in the stack is compared as "an address in the stack": where it is each compiler decides. What lies there is the
// function's work all the same, and nothing else shows it when the call is answered by a stand-in. So it is looked at byte by byte, as it is at the call.
// How far a record goes no instruction says, and behind it lies another local, which another compiler has elsewhere. A byte is compared only where both
// builds say by their own code that it belongs to what was handed on:
//   - the address handed on is one the function takes (lea reg, [ebp-8]), and it takes no other between that and the byte;
//   - the function does not read the byte by its place in the frame, as it would a variable of its own -- or it is the record's whoever reads it: of a store
//     that begins at the address itself, or filled by one instruction together with the bytes before it, from the address on (rep movs, a loop);
//   - the function itself stored it last, and not by a push: that keeps a register of the caller's, or hands an argument on. What a function it called or a
//     stand-in put there is not its work.
// Where EBP holds the frame, its code alone says which addresses are taken and which places read. Where ESP does, the runs say it, gathered over all inputs; as
// long as one such instruction never ran, only the bytes that are the record's whoever reads them are compared.

#include <algorithm>
#include <array>
#include <format>
#include <functional>
#include <map>
#include <set>
#include <unordered_map>

#include "core/fs.hpp"
#include "core/text.hpp"
#include "emulate/native_trace.hpp"
#include "verify/lanes/win32_internal.hpp"

namespace cb::verify::lanes::win32 {

namespace {

using Log = emulate::native_trace::StackLog;

constexpr std::int64_t kLongest = 1024;       // bytes of one record
constexpr std::size_t kRecords = 64;          // of one run
constexpr std::size_t kWords = 8;             // the words looked at as arguments of a function of the module
constexpr std::size_t kPieces = 3;            // as many stores of one instruction fill a block
constexpr std::array<std::uint8_t, 5> kFillings = {0xA5, 0x5A, 0xFF, 0x01, 0x80};   // of the stack

// ---- what the code says ----------------------------------------------------------------------------------------------------------------

struct Place {
    bool ebp = false;            // [ebp + offset], else [esp + offset]
    std::int64_t offset = 0;
    std::int64_t size = 0;
};

// The memory operand of an instruction when it is a fixed place in the frame.
std::optional<Place> place_in(std::string_view operands) {
    const std::size_t open = operands.find('['), close = operands.find(']');
    if (open == std::string_view::npos || close == std::string_view::npos || close < open + 4) return std::nullopt;
    const std::string_view inside = operands.substr(open + 1, close - open - 1), base = inside.substr(0, 3), rest = inside.substr(3);
    if (base != "ebp" && base != "esp") return std::nullopt;
    Place out{.ebp = base == "ebp"};
    if (!rest.empty()) {
        const bool less = rest.starts_with(" - ");
        if (!less && !rest.starts_with(" + ")) return std::nullopt;
        const std::string_view number = rest.substr(3);
        const auto value = number.starts_with("0x") ? text::parse_int<std::int64_t>(number.substr(2), 16) : text::parse_int<std::int64_t>(number, 10);
        if (!value) return std::nullopt;   // (an index)
        out.offset = less ? -*value : *value;
    }
    static constexpr std::array<std::pair<std::string_view, std::int64_t>, 6> kSizes = {{{"tbyte ptr", 10}, {"byte ptr", 1}, {"dword ptr", 4}, {"qword ptr", 8}, {"xword ptr", 10}, {"word ptr", 2}}};
    const std::string_view before = operands.substr(0, open);
    for (const auto& [word, size] : kSizes)
        if (before.find(word) != std::string_view::npos) {
            out.size = size;
            break;
        }
    return out;
}

// Whether an instruction takes a value from its memory operand for itself. One that changes it in place (`or [x], 4`) does to a record what a store does.
bool reads_memory(const platforms::Insn& i) {
    const std::size_t comma = i.op_str.find(','), open = i.op_str.find('[');
    if (comma != std::string::npos && comma < open) return true;
    static const std::set<std::string, std::less<>> kFirst = {"cmp", "test", "push", "call", "jmp", "mul", "imul", "div", "idiv"};
    return kFirst.contains(i.mnemonic) || (i.mnemonic.starts_with("f") && !i.mnemonic.starts_with("fst") && !i.mnemonic.starts_with("fist") && !i.mnemonic.starts_with("fnst"));
}

struct Code {
    std::uint32_t from = 0, to = 0;
    bool framed = false;                         // it begins push ebp / mov ebp, esp
    bool calls_itself = false;
    std::map<std::uint64_t, Place> takes, reads;
    std::map<std::uint64_t, std::uint32_t> calls;
    std::set<std::uint64_t> pushes;
};

std::optional<Code> code_of(const platforms::Decoder& decoder, const emulate::emulator::LoadedModule& module, std::uint32_t at) {
    if (at < module.va0) return std::nullopt;
    const auto found = module.functions.find(at - module.va0);
    if (found == module.functions.end() || found->second > module.code.size()) return std::nullopt;
    Code out;
    out.from = at, out.to = module.va0 + found->second;
    const ByteView code = ByteView(module.code).subspan(at - module.va0, out.to - at);
    out.framed = code.size() > 3 && code[0] == 0x55 && ((code[1] == 0x8B && code[2] == 0xEC) || (code[1] == 0x89 && code[2] == 0xE5));
    for (std::size_t from = 0; from < code.size();) {
        for (const platforms::Insn& i : decoder.disasm(code.subspan(from), at + from)) {
            from = static_cast<std::size_t>(i.address - at) + i.size;
            if (i.mnemonic.starts_with("push")) out.pushes.insert(i.address);
            if (i.mnemonic == "call" && i.op_str.starts_with("0x")) {
                const auto target = text::parse_int<std::int64_t>(std::string_view(i.op_str).substr(2), 16);
                if (!target) continue;
                out.calls[i.address] = static_cast<std::uint32_t>(*target);
                if (*target == at) out.calls_itself = true;
            } else if (const auto place = place_in(i.op_str)) {
                if (i.mnemonic == "lea") out.takes[i.address] = *place;
                else if (reads_memory(i)) out.reads[i.address] = *place;
            }
        }
        ++from;   // (a table among the code)
    }
    return out;
}

// ---- what the runs say -----------------------------------------------------------------------------------------------------------------

enum class Who : std::uint8_t { Nobody, Function, Other };
struct Cell {
    std::uint8_t value = 0;
    Who who = Who::Nobody;
};
struct Record {
    std::string callee;
    std::int64_t at = 0;            // from the stack pointer the function was entered with
    std::vector<Cell> cells;
    std::int64_t certain = 0;       // as many bytes from the address on are the record's, whoever reads them
};
using Key = std::pair<std::size_t, std::size_t>;   // call, argument
struct Seen {
    std::map<Key, Record> imports, functions;
    std::vector<std::uint32_t> called;             // the functions of the module, as the original names them
};
// One side: its code, and what all its runs showed of its frame.
struct Side {
    std::filesystem::path module;
    std::uint64_t function = 0;
    std::optional<std::uint64_t> rebuild_of;
    Code code;
    std::set<std::int64_t> taken, read;            // addresses; bytes
    std::set<std::uint64_t> unknown;               // the instructions that take or read a place no run or frame has told yet

    void note(const Place& place, std::int64_t at, bool takes) {
        if (takes) taken.insert(at);
        else for (std::int64_t k = 0; k < place.size; ++k) read.insert(at + k);
    }
};

std::uint32_t named(const Context& context, const Side& side, std::uint32_t target) {
    if (!side.rebuild_of) return target;
    const auto found = context.original_of.find(target);
    return found != context.original_of.end() ? found->second : target;   // (a function that was not built: the original's own)
}

std::optional<Seen> run_of(const Context& context, Side& side, const Vector& v) {
    Log log;
    for (const auto* const places : {&side.code.takes, &side.code.reads})
        for (const auto& [pc, place] : *places) log.registers_at.insert(pc);
    for (const auto& [pc, target] : side.code.calls) log.registers_at.insert(pc);
    std::uint32_t entered = 0;
    const std::optional<emulate::Run> run = logged_run(context, side.module, side.function, v, side.rebuild_of, log, entered);
    if (!run || log.full) return std::nullopt;

    struct Stored {
        Cell cell;
        std::uint64_t pc = 0, begins = 0;          // the store: its instruction, and where it began
    };
    std::unordered_map<std::uint64_t, Stored> memory;
    std::map<std::uint64_t, std::size_t> stores;   // of each instruction
    const auto word = [&](std::uint64_t at) -> std::optional<std::uint32_t> {
        std::uint32_t out = 0;
        for (std::uint32_t k = 0; k < 4; ++k) {
            const auto found = memory.find(at + k);
            if (found == memory.end()) return std::nullopt;
            out |= std::uint32_t{found->second.cell.value} << (8 * k);
        }
        return out;
    };
    Seen out;
    const auto take = [&](std::map<Key, Record>& into, Key key, std::string callee, std::uint64_t at) {
        if (at < log.stack.lo || at >= entered || into.size() >= kRecords) return;
        Record r{.callee = std::move(callee), .at = static_cast<std::int64_t>(at) - entered};
        bool store = true, block = true;   // all bytes so far are of the one store that begins at the address; of one instruction
        std::uint64_t pc = 0;
        for (std::uint64_t a = at; a < entered && a < at + kLongest; ++a) {
            const auto found = memory.find(a);
            const Stored s = found != memory.end() ? found->second : Stored{};
            if (a == at) pc = s.pc;
            const bool same = s.cell.who == Who::Function && s.pc == pc;
            store = store && same && s.begins == at;
            block = block && same && stores[s.pc] >= kPieces;
            if (store || block) ++r.certain;
            r.cells.push_back(s.cell);
        }
        into.emplace(key, std::move(r));
    };

    std::size_t import = 0, counted = 0;
    bool answered = false;   // the events since are what the stand-in of the last call counted gives back
    for (const Log::Event& e : log.events) {
        if (e.kind != Log::Kind::Given) answered = false;
        switch (e.kind) {
        case Log::Kind::Store:
        case Log::Kind::Given: {
            const bool own = e.kind == Log::Kind::Store && side.code.from <= e.pc && e.pc < side.code.to && !side.code.pushes.contains(e.pc);
            if (own) ++stores[e.pc];
            for (std::uint32_t k = 0; k < std::min<std::uint32_t>(e.size, 8); ++k) memory[e.address + k] = {{static_cast<std::uint8_t>(e.value >> (8 * k)), own ? Who::Function : Who::Other}, e.pc, e.address};
            for (std::uint32_t k = 8; k < e.size; ++k) memory.erase(e.address + k);   // (more than the log has the value of)
            // What a call fills is its own to say, whatever lay there before.
            if (answered)
                for (auto at = out.imports.lower_bound({counted - 1, 0}); at != out.imports.end(); ++at)
                    for (std::uint32_t k = 0; k < e.size; ++k) {
                        const std::int64_t j = static_cast<std::int64_t>(e.address + k) - entered - at->second.at;
                        if (j >= 0 && j < static_cast<std::int64_t>(at->second.cells.size())) at->second.cells[static_cast<std::size_t>(j)].who = Who::Other;
                    }
            break;
        }
        case Log::Kind::Import: {
            if (import >= run->calls.size()) return std::nullopt;
            const emulate::Call& call = run->calls[import++];
            if (!call.name || Win32Lane::is_noise(*call.name)) break;
            const std::size_t n = counted++;
            answered = true;
            if (call.args)
                for (std::size_t i = 0; i < call.args->size(); ++i)
                    take(out.imports, {n, i}, Win32Lane::normalise_import(*call.name), static_cast<std::uint64_t>((*call.args)[i]) & 0xFFFFFFFFu);
            break;
        }
        case Log::Kind::Registers: {
            side.unknown.erase(e.pc);
            const auto at_place = [&](const Place& p) { return static_cast<std::int64_t>(p.ebp ? e.value : e.address) + p.offset - entered; };
            if (const auto t = side.code.takes.find(e.pc); t != side.code.takes.end()) side.note(t->second, at_place(t->second), true);
            if (const auto r = side.code.reads.find(e.pc); r != side.code.reads.end()) side.note(r->second, at_place(r->second), false);
            const auto c = side.code.calls.find(e.pc);
            if (c == side.code.calls.end()) break;
            const std::uint32_t name = named(context, side, c->second);
            for (std::size_t i = 0; i < kWords; ++i) {
                const auto given = word(e.address + 4 * i);
                if (!given) break;
                take(out.functions, {out.called.size(), i}, std::format("sub_{:x}", name), *given);
            }
            out.called.push_back(name);
            break;
        }
        }
    }
    return out;
}

// ---- two records -----------------------------------------------------------------------------------------------------------------------

// How many bytes from `r` on belong to it, as far as its side's code says, and whether one of them does.
std::int64_t length_of(const Side& side, const Record& r) {
    if (!side.taken.contains(r.at)) return 0;
    const auto next = side.taken.upper_bound(r.at);
    const std::int64_t end = next != side.taken.end() ? std::min<std::int64_t>(*next, 0) : 0;
    return std::min<std::int64_t>(end - r.at, static_cast<std::int64_t>(r.cells.size()));
}
bool belongs(const Side& side, const Record& r, std::int64_t j) { return j < r.certain || (side.unknown.empty() && !side.read.contains(r.at + j)); }

std::optional<std::uint32_t> word_of(const Record& r, std::int64_t at) {
    if (at < 0 || at + 4 > static_cast<std::int64_t>(r.cells.size())) return std::nullopt;
    std::uint32_t out = 0;
    for (std::int64_t k = 0; k < 4; ++k) {
        const Cell& c = r.cells[static_cast<std::size_t>(at + k)];
        if (c.who != Who::Function) return std::nullopt;
        out |= std::uint32_t{c.value} << (8 * k);
    }
    return out;
}

// The bytes the rebuild has otherwise, each by its distance from the record's start. `same_word`: whether two different words are the same address.
std::vector<std::int64_t> apart(const Side& original, const Record& a, const Side& rebuilt, const Record& b, const std::function<bool(std::uint32_t, std::uint32_t)>& same_word) {
    std::vector<std::int64_t> out;
    const std::int64_t n = std::min(length_of(original, a), length_of(rebuilt, b));
    for (std::int64_t j = 0; j < n; ++j) {
        const Cell x = a.cells[static_cast<std::size_t>(j)], y = b.cells[static_cast<std::size_t>(j)];
        if (x.who == Who::Other || y.who == Who::Other || (x.who == y.who && (x.who == Who::Nobody || x.value == y.value))) continue;
        if (!belongs(original, a, j) || !belongs(rebuilt, b, j)) continue;
        bool address = false;
        for (std::int64_t from = j - 3; from <= j && !address; ++from) {
            const auto one = word_of(a, from), other = word_of(b, from);
            address = one && other && same_word(*one, *other);
        }
        if (!address) out.push_back(j);
    }
    return out;
}

}  // namespace

std::string records(const Context& context, const Win32Lane::Item& item, const std::vector<Logged>& inputs) {
    if (inputs.empty()) return {};
    Side original{.module = context.original, .function = item.va}, rebuilt{.module = item.dll, .function = item.entry, .rebuild_of = item.va};
    {
        auto lease = context.tracers.acquire();
        const auto one = lease.get().load(fs::to_text(context.original)), other = lease.get().load(fs::to_text(item.dll));
        const auto entry = static_cast<std::uint32_t>(item.entry < other->va0 ? context.image_span(item.dll).first + item.entry : item.entry);
        const auto a = code_of(context.decoder(), *one, item.va), b = code_of(context.decoder(), *other, entry);
        if (!a || !b || a->takes.empty() || a->calls_itself || b->calls_itself) return {};
        original.code = *a, rebuilt.code = *b;
    }
    // (a frame that EBP holds is known without a run)
    for (Side* const side : {&original, &rebuilt}) {
        for (const auto* const places : {&side->code.takes, &side->code.reads})
            for (const auto& [pc, place] : *places) {
                if (side->code.framed && place.ebp) side->note(place, place.offset - 4, places == &side->code.takes);
                else side->unknown.insert(pc);
            }
    }
    struct Pair {
        const Logged* input = nullptr;
        Seen a, b;
    };
    std::vector<Pair> pairs;
    for (const Logged& input : inputs) {
        auto a = run_of(context, original, input.original);
        if (!a || (a->imports.empty() && a->functions.empty())) continue;
        auto b = run_of(context, rebuilt, input.rebuilt);
        if (b) pairs.push_back({&input, std::move(*a), std::move(*b)});
    }

    for (const Pair& p : pairs) {
        std::vector<std::optional<Seen>> refilled, refilled_rebuilt;   // the runs with something else left in the stack, made when a difference asks for them
        const std::vector<std::int64_t>& args = p.input->original.given ? *p.input->original.given : p.input->original.args;
        const auto span = context.image_span(item.dll);
        const auto same_word = [&](std::uint32_t x, std::uint32_t y) {
            lane_common::ArgumentContext shown;
            shown.inputs = args;
            shown.small = true;
            shown.frame = {lane_common::AddressRange{Win32Lane::kStackLow, Win32Lane::kStackHigh}, std::nullopt};
            const std::string one = lane_common::argument(x, shown);
            shown.frame.back() = lane_common::AddressRange{static_cast<std::int64_t>(span.first), static_cast<std::int64_t>(span.second)};
            const auto function = context.original_of.find(y);
            return one == lane_common::argument(function != context.original_of.end() ? function->second : y, shown);
        };
        for (const auto part : {&Seen::imports, &Seen::functions}) {
            if (part == &Seen::functions && p.a.called != p.b.called) continue;   // (one of them calls a helper of its compiler's: which call is which is not known)
            for (const auto& [key, a] : p.a.*part) {
                const auto other = (p.b.*part).find(key);
                if (other == (p.b.*part).end()) continue;
                for (const std::int64_t j : apart(original, a, rebuilt, other->second, same_word)) {
                    if (refilled.empty())
                        for (const std::uint8_t byte : kFillings) refilled.push_back(run_of(context, original, Win32Lane::with_leftovers(p.input->original, byte)));
                    const auto at = static_cast<std::size_t>(j);
                    const bool its_own = std::ranges::all_of(refilled, [&](const std::optional<Seen>& again) {
                        if (!again) return false;
                        const auto same = ((*again).*part).find(key);
                        return same != ((*again).*part).end() && same->second.callee == a.callee && same->second.at == a.at && same->second.cells[at].who == a.cells[at].who &&
                               same->second.cells[at].value == a.cells[at].value;
                    });
                    if (!its_own) continue;   // (what nothing gave it)
                    // (the rebuild may store what lay there itself: the C of GDI32's BFF3AD45 puts a word into a variable of four bytes, `x = x & 0xFFFF0000`,
                    // where the original stores two bytes)
                    if (a.cells[at].who == Who::Nobody) {
                        if (refilled_rebuilt.empty())
                            for (const std::uint8_t byte : kFillings) refilled_rebuilt.push_back(run_of(context, rebuilt, Win32Lane::with_leftovers(p.input->rebuilt, byte)));
                        bool lay_there = true;
                        for (std::size_t k = 0; k < kFillings.size() && lay_there; ++k) {
                            lay_there = false;
                            if (!refilled_rebuilt[k]) break;
                            const auto& records = (*refilled_rebuilt[k]).*part;
                            const auto same = records.find(key);
                            lay_there = same != records.end() && same->second.at == other->second.at && same->second.cells[at].value == kFillings[k];
                        }
                        if (lay_there) continue;
                    }
                    const auto shown = [&](const Record& r) { return r.cells[at].who == Who::Nobody ? std::string("nothing") : std::format("{:02x}", r.cells[at].value); };
                    return std::format("call #{} of {} {}: argument {} points at what the function wrote, and byte {} of it differs: {} vs {}", key.first, part == &Seen::imports ? "an import" : "a function", a.callee,
                                       key.second, j, shown(a), shown(other->second));
                }
            }
        }
    }
    return {};
}

}  // namespace cb::verify::lanes::win32
