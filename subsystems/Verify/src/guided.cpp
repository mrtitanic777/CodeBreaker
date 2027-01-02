// verify/guided.cpp -- see guided.hpp.

#include "verify/guided.hpp"

#include <algorithm>
#include <array>
#include <deque>
#include <set>
#include <tuple>

#include "core/error.hpp"

namespace cb::verify::guided {

namespace {

constexpr std::size_t kMaxPlaces = 6;          // places tried for one operand
constexpr std::uint64_t kArgSlotsScanned = 32; // words from the first argument that count as "an argument"
constexpr std::size_t kMaxAnswers = 4;         // calls tried whose answer held the value
constexpr std::size_t kMoreAnswers = 12;       // ... for a jump seen going one way only: a 0 is in many (NETDI's 32:01AA tests GetProcAddress's after three later calls)
constexpr std::size_t kLately = 6;
constexpr std::size_t kFollowed = 24;          // jumps of an input followed up
constexpr int kFixedTries = 12;                // fixed changes tried per round when nothing else opened a branch
constexpr std::size_t kSitesPerJump = 3;       // inputs that reached a one-sided jump, each tried
constexpr std::size_t kMemHitsPerBlock = 2;    // places in one memory block that hold a value

// The low `size` bytes (size 1..8).
constexpr std::uint64_t mask_of(unsigned size) {
    return size >= 8 ? ~std::uint64_t{0} : (std::uint64_t{1} << (8 * size)) - 1;
}

// SplitMix64: a tiny generator with a fixed definition, so a run is reproducible everywhere.
class Rng {
public:
    explicit Rng(std::uint64_t seed) : state_(seed) {}
    std::uint64_t next() {
        std::uint64_t z = (state_ += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    }
    std::size_t below(std::size_t n) { return static_cast<std::size_t>(next() % n); } // n > 0; the bias is negligible
    double unit() { return static_cast<double>(next() >> 11) * (1.0 / 9007199254740992.0); } // [0, 1)
private:
    std::uint64_t state_;
};

// `value` as `size` bytes in the machine's byte order.
Bytes encode(std::uint64_t value, unsigned size, ByteOrder order) {
    Bytes out(size);
    for (unsigned i = 0; i < size; ++i) {
        const unsigned shift = 8 * (order == ByteOrder::Little ? i : size - 1 - i);
        out[i] = static_cast<std::uint8_t>(value >> shift);
    }
    return out;
}

std::set<std::pair<std::uint64_t, bool>> edges_of(const Observation& obs) {
    std::set<std::pair<std::uint64_t, bool>> out;
    for (const Branch& b : obs.branches)
        out.emplace(b.address, b.taken);
    return out;
}

} // namespace

const std::array<std::uint64_t, 12> kInteresting = {0,    1,     2,      0xFFFFFFFF, 0x7FFFFFFF, 0x80000000,
                                                    0xFF, 0x100, 0xFFFF, 0x10000,    0x40,       0x8000};

CompareOp parse_compare_op(std::string_view m) {
    if (m == "test")
        return CompareOp::Test;
    if (m == "and")
        return CompareOp::And;
    if (m == "or")
        return CompareOp::Or;
    if (m == "dec")
        return CompareOp::Dec;
    if (m == "inc")
        return CompareOp::Inc;
    if (m == "add")
        return CompareOp::Add;
    if (m == "xor")
        return CompareOp::Xor;
    return CompareOp::Other;
}

std::vector<Flip> flips(const Compare& cmp) {
    const std::uint64_t mask = mask_of(cmp.size);
    const std::uint64_t a = cmp.a, b = cmp.b;
    switch (cmp.op) {
    case CompareOp::Test:
    case CompareOp::And:
    case CompareOp::Or:
        if (a == b) { // a zero test: zero or not (`mov ax, [78h] / or ax, [7Ah]`, a far pointer's: only the second is known by where it is)
            if (cmp.b_at && !cmp.a_at)
                return {{0, a, a == 0 ? 1u : 0u}, {1, b, b == 0 ? 1u : 0u}};
            // (and a sign test: below zero or not)
            const std::uint64_t sign = mask ^ (mask >> 1);
            return {{0, a, a == 0 ? 1u : 0u}, {0, a, (a & sign) != 0 ? 1u : mask}};
        }
        break;
    default:
        break;
    }
    if (cmp.op == CompareOp::Test || cmp.op == CompareOp::And) // a flag test: the bits, set or clear
        return {{0, a, (a | b) & mask}, {0, a, (a & ~b) & mask}, {1, b, (b | a) & mask}};
    switch (cmp.op) {
    case CompareOp::Dec:
    case CompareOp::Inc:
    case CompareOp::Add:
    case CompareOp::Xor:
    case CompareOp::Or:
        return {{0, a, (cmp.op != CompareOp::Inc ? b : std::uint64_t{0} - b) & mask}, {0, a, 0}};
    default:
        break;
    }
    std::vector<Flip> out;
    for (int k = 0; k < 2; ++k) {
        const std::uint64_t seen = k == 0 ? a : b, other = k == 0 ? b : a;
        for (std::uint64_t want : {other, other + 1, other - 1}) {
            want &= mask;
            if (want != seen)
                out.push_back({k, seen, want});
        }
    }
    return out;
}

std::optional<Compare> first_compared(std::span<const Branch> branches, std::size_t at) {
    constexpr std::size_t kMostSteps = 64;
    if (at >= branches.size() || !branches[at].compare)
        return std::nullopt;
    constexpr std::uint64_t kMostUnseen = 16;
    Compare last = *branches[at].compare;
    std::optional<std::uint64_t> began_at;
    if (last.op != CompareOp::Other && last.op != CompareOp::Dec)
        return last;
    const std::uint64_t mask = mask_of(last.size);
    std::uint64_t value = last.a & mask, off = 0;
    for (std::size_t i = at, steps = 0; i-- > 0 && steps < kMostSteps; ++steps) {
        if (!branches[i].compare)
            break;
        const Compare& c = *branches[i].compare;
        if (c.size != last.size || (c.op != CompareOp::Other && c.op != CompareOp::Dec))
            break;
        if ((c.a & mask) == value) // (a compare that left it as it was)
            continue;
        const std::uint64_t unseen = (c.a - c.b - value) & mask; // (`dec ax / dec ax / jz`: no jump tells of the first)
        if (unseen > kMostUnseen)
            break;
        off += c.b + unseen;
        value = c.a & mask;
        began_at = c.a_at;
    }
    if ((off & mask) != 0) {
        last.a = (last.a + off) & mask;
        last.b = (last.b + off) & mask;
        last.a_at = began_at;
        last.b_at.reset();
    }
    return last;
}

std::vector<Place> places(const Input& v, const Observation& obs, const Compare& cmp, int operand, std::uint64_t value,
                          unsigned size, const Machine& machine, bool origins, std::size_t answers) {
    std::vector<Place> found;
    const std::optional<std::uint64_t> at = operand == 0 ? cmp.a_at : cmp.b_at;
    const std::uint64_t w = machine.word;
    if (at) {
        if (obs.args_at && obs.stack_args_at.value_or(*obs.args_at) <= *at && *at < *obs.args_at + w * kArgSlotsScanned &&
            (*at - *obs.args_at) % w + size <= w) {
            const std::uint64_t byte = (*at - *obs.args_at) % w;
            found.push_back({PlaceKind::Arg, (*at - *obs.args_at) / w,
                             machine.order == ByteOrder::Little ? byte : w - size - byte});
        } else if (!(obs.stack_low <= *at && *at < obs.stack_high)) { // (not the function's own frame)
            found.push_back({PlaceKind::Addr, *at, 0});
        }
    }
    const std::uint64_t mask = mask_of(size);
    for (std::size_t i = 0; i < v.args.size(); ++i)
        if ((v.args[i] & mask) == value)
            found.push_back({PlaceKind::Arg, i, 0});
    if (v.stub_ret && (*v.stub_ret & mask) == value)
        found.push_back({PlaceKind::StubRet, 0, 0});
    if (value != 0 && (size == 1 || size == 2 || size == 4)) {
        const Bytes needle = encode(value, size, machine.order);
        const std::vector<MemInit> none;
        const std::vector<MemInit>& blocks = v.mem_init ? *v.mem_init : none;
        for (std::size_t j = 0; j < blocks.size(); ++j) {
            const Bytes& data = blocks[j].data;
            std::size_t hits = 0;
            auto pos = std::search(data.begin(), data.end(), needle.begin(), needle.end());
            while (pos != data.end() && hits < kMemHitsPerBlock) {
                found.push_back({PlaceKind::Mem, j, static_cast<std::uint64_t>(pos - data.begin())});
                ++hits;
                pos = std::search(pos + 1, data.end(), needle.begin(), needle.end());
            }
        }
    }
    std::vector<Place> out; // the first six, each once
    for (const Place& f : found)
        if (std::find(out.begin(), out.end(), f) == out.end())
            out.push_back(f);
    if (out.size() > kMaxPlaces)
        out.resize(kMaxPlaces);
    std::size_t calls = 0;
    for (auto it = obs.answered.rbegin(); it != obs.answered.rend() && calls < answers; ++it)
        for (unsigned byte = 0; byte < 2 * machine.word && calls < answers; byte += origins && size == 1 ? 1 : machine.word)
            if ((it->second >> (8 * byte) & mask) == value && (byte == 0 || size <= machine.word)) {
                out.push_back({PlaceKind::Answer, 0, byte, it->first, it->second});
                ++calls;
            }
    if (origins && size == 2 * machine.word) { // (or two answers side by side, a word each)
        const std::uint64_t word = mask_of(machine.word);
        for (std::size_t i = obs.answered.size(); i-- > 1 && calls < answers;)
            if (obs.answered[i - 1].second == (value & word) && obs.answered[i].second == value >> (8 * machine.word)) {
                out.push_back({PlaceKind::Answer, 0, 0, obs.answered[i - 1].first, obs.answered[i - 1].second, obs.answered[i].first});
                ++calls;
            }
    }
    return out;
}

Input put(const Input& v, const Place& place, std::uint64_t value, unsigned size, const Machine& machine) {
    Input out = v;
    const std::uint64_t mask = mask_of(size);
    const std::uint64_t wmask = mask_of(machine.word);
    switch (place.kind) {
    case PlaceKind::Arg: {
        CB_ASSERT(place.offset < 8, "a byte offset inside an argument word");
        if (out.args.size() <= place.index)
            out.args.resize(static_cast<std::size_t>(place.index) + 1, 0);
        const unsigned shift = static_cast<unsigned>(8 * place.offset);
        std::uint64_t& word = out.args[static_cast<std::size_t>(place.index)];
        word = (word & ~(mask << shift) & wmask) | ((value & mask) << shift);
        break;
    }
    case PlaceKind::StubRet:
        out.stub_ret = (out.stub_ret.value_or(0) & ~mask & wmask) | (value & mask);
        break;
    case PlaceKind::Answer: {
        const unsigned shift = static_cast<unsigned>(8 * place.offset);
        if (!place.second.empty()) {
            out.answers[place.name] = value & wmask;
            out.answers[place.second] = (value & mask) >> (8 * machine.word);
            break;
        }
        out.answers[place.name] = (place.whole & ~(mask << shift)) | ((value & mask) << shift);
        break;
    }
    case PlaceKind::Addr:
        if (!out.mem_init)
            out.mem_init.emplace();
        out.mem_init->push_back({place.index, encode(value, size, machine.order)});
        break;
    case PlaceKind::Mem: {
        CB_ASSERT(out.mem_init && place.index < out.mem_init->size(),
                  "a place in a memory block the input does not set");
        Bytes& data = (*out.mem_init)[static_cast<std::size_t>(place.index)].data;
        CB_ASSERT(place.offset <= data.size(), "a place past the end of its memory block");
        const Bytes piece = encode(value, size, machine.order);
        // `places` only finds values that lie wholly inside the block; written wider than what is left, the block grows
        const std::size_t end = static_cast<std::size_t>(place.offset) + piece.size();
        if (end > data.size())
            data.resize(end, 0);
        std::copy(piece.begin(), piece.end(), data.begin() + static_cast<std::ptrdiff_t>(place.offset));
        break;
    }
    }
    return out;
}

void Origin::done(Op op, std::uint64_t by, unsigned width) {
    const std::uint64_t mask = mask_of(width), x = value & mask, before = value;
    std::uint64_t made = 0;
    switch (op) {
    case Op::Add: made = x + by; break;
    case Op::Xor: made = x ^ by; break;
    case Op::And: made = x & by; break;
    case Op::Or: made = x | by; break;
    case Op::ShiftLeft: made = by < 64 ? x << by : 0; break;
    case Op::ShiftRight: made = by < 64 ? x >> by : 0; break;
    case Op::Multiply: made = x * by; break;
    case Op::Negate: made = std::uint64_t{0} - x; break;
    case Op::Not: made = ~x; break;
    case Op::ZeroExtend: made = value & mask_of(static_cast<unsigned>(by)); break;
    case Op::SignExtend: {
        const std::uint64_t low = mask_of(static_cast<unsigned>(by)), sign = low ^ (low >> 1);
        made = ((value & low) ^ sign) - sign;
        break;
    }
    }
    steps.push_back({op, by, width, before});
    value = made & mask;
}

std::optional<std::uint64_t> worked_back(const Origin& origin, std::uint64_t wanted, unsigned size) {
    std::uint64_t w = (origin.value & ~mask_of(size)) | (wanted & mask_of(size));
    for (auto s = origin.steps.rbegin(); s != origin.steps.rend(); ++s) {
        const std::uint64_t mask = mask_of(s->size), by = s->by & mask;
        if ((w & ~mask) != 0) return std::nullopt;
        std::uint64_t x = 0;
        switch (s->op) {
        case Origin::Op::Add: x = w - by; break;
        case Origin::Op::Xor: x = w ^ by; break;
        case Origin::Op::And:
            if ((w & ~by) != 0) return std::nullopt;
            x = w | (s->before & ~by);
            break;
        case Origin::Op::Or:
            if ((by & ~w) != 0) return std::nullopt;
            x = (w & ~by) | (s->before & by);
            break;
        case Origin::Op::ShiftLeft:
            if (by >= 64 || (w & ((std::uint64_t{1} << by) - 1)) != 0) return std::nullopt;
            x = w >> by;
            break;
        case Origin::Op::ShiftRight:
            if (by >= 64 || ((w << by) & mask) >> by != w) return std::nullopt;
            x = (w << by) | (s->before & ((std::uint64_t{1} << by) - 1));
            break;
        case Origin::Op::Multiply:
            if (by == 0 || w % by != 0) return std::nullopt;
            x = w / by;
            break;
        case Origin::Op::Negate: x = std::uint64_t{0} - w; break;
        case Origin::Op::Not: x = ~w; break;
        case Origin::Op::ZeroExtend:
        case Origin::Op::SignExtend: {
            const std::uint64_t low = mask_of(static_cast<unsigned>(s->by)), sign = low ^ (low >> 1);
            const std::uint64_t again = s->op == Origin::Op::ZeroExtend ? w & low : (((w & low) ^ sign) - sign) & mask;
            if (again != w) return std::nullopt;
            w = (s->before & ~low) | (w & low);
            continue;
        }
        }
        w = (s->before & ~mask) | (x & mask);
    }
    if ((w & ~mask_of(origin.size)) != 0) return std::nullopt;
    return w;
}

std::optional<Input> put(const Input& v, const Origin& origin, std::uint64_t value, unsigned size, const Machine& machine) {
    const std::optional<std::uint64_t> there = worked_back(origin, value, size);
    if (!there) return std::nullopt;
    Input out = v;
    switch (origin.kind) {
    case Origin::Kind::Arg: return put(v, Place{PlaceKind::Arg, origin.index, 0}, *there, std::min(origin.size, machine.word), machine);
    case Origin::Kind::Answer: out.answers[origin.name] = *there; return out;
    case Origin::Kind::Memory: break;
    }
    if (!out.mem_init) out.mem_init.emplace();
    // (the last block there is written last: what it was given before at that very place goes)
    std::erase_if(*out.mem_init, [&](const MemInit& m) { return m.address == origin.index && m.data.size() == origin.size; });
    out.mem_init->push_back({origin.index, encode(*there, origin.size, machine.order)});
    return out;
}

std::vector<Input> guided_inputs(const Run& run, std::span<const Input> seeds, const Options& options) {
    Rng rng(options.seed);
    const Machine& machine = options.machine;
    const std::uint64_t wmask = mask_of(machine.word);

    std::set<std::pair<std::uint64_t, bool>> seen_edges;
    std::unordered_set<std::uint64_t> seen_reach;
    std::deque<Seen> pool; // seeds and kept inputs; a deque so references stay valid as inputs are added

    // (with patience: how often a run took each direction, roughly, is news as well -- a loop that compares eight bytes and leaves at the first that differs
    // goes one further each time, over the same instructions)
    std::set<std::tuple<std::uint64_t, bool, int>> seen_counts;
    const auto counts_fresh = [&](const Observation& o) {
        if (options.patience == 0)
            return false;
        std::map<std::pair<std::uint64_t, bool>, int> times;
        for (const Branch& b : o.branches)
            ++times[{b.address, b.taken}];
        bool fresh = false;
        for (const auto& [e, n] : times)
            fresh |= seen_counts.emplace(e.first, e.second, n <= 8 ? n : n < 16 ? 9 : n < 64 ? 10 : 11).second;
        return fresh;
    };
    auto learn = [&](const Observation& o) {
        counts_fresh(o);
        for (const auto& e : edges_of(o))
            seen_edges.insert(e);
        seen_reach.insert(o.reach.begin(), o.reach.end());
    };
    for (const Seen& s : options.observed) {
        learn(s.observation);
        pool.push_back(s);
    }
    for (const Input& v : seeds) {
        std::optional<Observation> o = run(v);
        if (!o)
            continue;
        learn(*o);
        pool.push_back({v, std::move(*o)});
    }
    if (pool.empty())
        return {};
    std::set<std::size_t> followed;        // of the others, those followed up

    std::vector<Input> kept;
    std::set<Input> tried;
    int spent = 0;
    const auto budget_left = [&] { return spent < options.budget; };
    const auto room = [&] { return kept.size() < static_cast<std::size_t>(options.keep); };

    // Run `v`; keep it if the original now takes a direction or runs an instruction no input did before.
    auto attempt = [&](const Input& v, bool start = false) {
        if (!budget_left() || !tried.insert(v).second)
            return false;
        ++spent;
        std::optional<Observation> o = run(v);
        if (!o)
            return false;
        bool fresh = false;
        for (const auto& e : edges_of(*o))
            fresh |= seen_edges.insert(e).second;
        for (std::uint64_t a : o->reach)
            fresh |= seen_reach.insert(a).second;
        const bool further = counts_fresh(*o);
        if (!fresh && (further || start)) { // (a step on the way, to go on from: not one to compare the two on)
            pool.push_back({v, std::move(*o)});
            return true;
        }
        if (!fresh)
            return false;
        kept.push_back(v);
        pool.push_back({v, std::move(*o)});
        return true;
    };

    for (const Input& v : options.first)
        attempt(v, true);
    const std::size_t given = pool.size(); // the inputs it started from

    // A jump seen going one way only, with the inputs (and comparisons) that reached it.
    struct Site {
        const Seen* seen;
        std::optional<Compare> compare;
    };
    // (with patience: a value a chain of subtractions tests, as the value it began with)
    const auto compared = [&](const Observation& o, std::size_t at) {
        return options.origins && options.patience > 0 ? first_compared(o.branches, at) : o.branches[at].compare;
    };
    auto frontier = [&] {
        std::map<std::uint64_t, std::set<bool>> taken;
        for (const auto& [a, t] : seen_edges)
            taken[a].insert(t);
        std::map<std::uint64_t, std::vector<Site>> out; // by address: the order the jumps are tried in
        for (const Seen& s : pool)
            for (std::size_t i = 0; i < s.observation.branches.size(); ++i)
                if (const Branch& b = s.observation.branches[i]; taken[b.address].size() == 1)
                    out[b.address].push_back({&s, compared(s.observation, i)});
        return out;
    };

    bool progress = true;
    int idle = 0;             // rounds in a row that opened nothing
    std::size_t round = 0;
    while ((progress || idle <= options.patience) && budget_left() && room()) {
        idle = progress ? 0 : idle;
        progress = false;
        // (with patience, each round takes other inputs that reached the jump)
        const std::size_t turn = options.patience > 0 ? kSitesPerJump * round : 0;
        ++round;
        // runs that ended at an address no memory can be at: memory there is, put where the address came from
        for (std::size_t k = 0; !options.pointers.empty() && k < pool.size() && budget_left() && room(); ++k) {
            if (!pool[k].observation.bad_pointer)
                continue;
            const Seen at = pool[k];
            for (const std::uint64_t p : options.pointers)
                if (const std::optional<Input> w = put(at.input, *at.observation.bad_pointer, p, machine.word, machine); w && attempt(*w)) {
                    progress = true;
                    break;
                }
        }
        for (const auto& [address, sites] : frontier()) {
            (void)address;
            if (!budget_left() || !room())
                break;
            // the first few inputs that reached this jump, each with what it compared
            for (std::size_t s = 0; s < std::min(sites.size(), kSitesPerJump); ++s) {
                const Site& site = sites[(turn + s) % sites.size()];
                const Seen& at = *site.seen;
                const std::optional<Compare>& c = site.compare;
                if (!c)
                    continue;
                const Input& v = at.input;
                bool done = false;
                for (const Flip& f : flips(*c)) {
                    if (const std::optional<Origin>& from = f.operand == 0 ? c->a_from : c->b_from)
                        if (const std::optional<Input> w = put(v, *from, f.wanted, c->size, machine); w && attempt(*w)) {
                            progress = done = true;
                            break;
                        }
                    std::vector<Place> where = places(v, at.observation, *c, f.operand, f.seen, c->size, machine, options.origins, options.origins ? kMoreAnswers : kMaxAnswers);
                    // not in the input as it is: try each argument (not with patience: a count compared with a constant took all of the budget that way)
                    if (where.empty() && options.patience == 0)
                        for (std::size_t i = 0; i < v.args.size(); ++i)
                            where.push_back({PlaceKind::Arg, i, 0});
                    for (const Place& place : where) {
                        if (attempt(put(v, place, f.wanted, c->size, machine))) {
                            progress = done = true;
                            break;
                        }
                    }
                    if (done || !budget_left())
                        break;
                }
                if (done)
                    break;
            }
        }
        // (with patience: what each input found opened is followed up, the last found first -- the jumps it took, from the last back, sent the other way)
        while (options.patience > 0 && budget_left() && room()) {
            std::size_t next = pool.size();
            while (next > given && followed.contains(next - 1))
                --next;
            if (next == given)
                break;
            --next;
            followed.insert(next);
            const Seen at = pool[next];
            std::set<std::uint64_t> done;
            for (auto b = at.observation.branches.rbegin(); b != at.observation.branches.rend() && done.size() < kFollowed; ++b) {
                if (!done.insert(b->address).second || !b->compare)
                    continue;
                const Compare c = *compared(at.observation, static_cast<std::size_t>(at.observation.branches.rend() - b) - 1);
                for (const Flip& f : flips(c))
                    for (const Place& place : places(at.input, at.observation, c, f.operand, f.seen, c.size, machine, options.origins))
                        progress |= attempt(put(at.input, place, f.wanted, c.size, machine));
            }
        }
        if (!progress && budget_left()) {
            // nothing above opened anything: fixed changes to inputs that are known to run
            for (int n = 0; n < std::min(kFixedTries, options.budget - spent); ++n) {
                // (with patience, half of the time one of the last found: what it opened leads on)
                const std::size_t lately = std::min<std::size_t>(pool.size() - given, kLately);
                const bool late = options.patience > 0 && lately > 0 && rng.unit() < 0.5;
                const Seen& from = late ? pool[pool.size() - 1 - rng.below(lately)] : pool[rng.below(pool.size())];
                Input w = from.input;
                const double r = rng.unit();
                const std::vector<Branch>& jumps = from.observation.branches;
                if (options.patience > 0 && !jumps.empty() && rng.unit() < 0.6) { // any jump it took, sent the other way: the last ones most
                    const std::size_t back = std::min(rng.below(jumps.size()), rng.below(jumps.size()));
                    const std::optional<Compare> c = compared(from.observation, jumps.size() - 1 - back);
                    if (!c)
                        continue;
                    const std::vector<Flip> ways = flips(*c);
                    if (ways.empty())
                        continue;
                    const Flip& f = ways[rng.below(ways.size())];
                    const std::vector<Place> where = places(w, from.observation, *c, f.operand, f.seen, c->size, machine, options.origins);
                    if (where.empty())
                        continue;
                    w = put(w, where[rng.below(where.size())], f.wanted, c->size, machine);
                } else if (!options.answer_values.empty() && !from.observation.answered.empty() && rng.unit() < 0.7) {
                    const auto& calls = from.observation.answered;
                    w.answers[calls[rng.below(calls.size())].first] = options.answer_values[rng.below(options.answer_values.size())];
                } else if (r < 0.25) {
                    const std::array<std::uint64_t, 4> returns = {0, 1, wmask, 2};
                    w.stub_ret = returns[rng.below(returns.size())];
                } else if (!w.args.empty()) {
                    std::uint64_t& arg = w.args[rng.below(w.args.size())];
                    arg = r < 0.75 ? kInteresting[rng.below(kInteresting.size())]
                                   : arg ^ (std::uint64_t{1} << rng.below(8 * machine.word));
                }
                if (attempt(w))
                    progress = true;
                if (!room())
                    break;
            }
        }
        if (!progress)
            ++idle;
    }
    return kept;
}

} // namespace cb::verify::guided
