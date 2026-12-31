// verify/lane_common.cpp -- see lane_common.hpp.
#include "verify/lane_common.hpp"

#include <algorithm>
#include <format>

#include "core/crypto.hpp"
#include "core/error.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/text.hpp"

namespace cb::verify::lane_common {

namespace {

// Byte `i` of an `n`-byte value as the emulator wrote it: little-endian bytes count from the low end, big-endian from
// the high end. A value holds at most eight bytes; the rest read as zero.
std::uint8_t byte_of(std::uint64_t value, std::size_t i, std::size_t n, bool little) {
    const std::size_t shift = 8 * (little ? i : n - 1 - i);
    return shift < 64 ? static_cast<std::uint8_t>((value >> shift) & 0xFF) : std::uint8_t{0};
}

// Text in single quotes, with the quote and the backslash escaped: how the digest names a tag or a token.
std::string single_quoted(std::string_view s) {
    std::string out = "'";
    for (char c : s) {
        if (c == '\'' || c == '\\') out += '\\';
        out += c;
    }
    out += '\'';
    return out;
}

constexpr std::string_view kRunsKind = "function_runs";   // what KeptRuns files
constexpr std::uint32_t kRunsLayout = 0x6672'0001;        // "fr", layout 1

// A number in as few bytes as it takes, seven bits each, the lowest first.
void number(io::ByteWriter& w, std::uint64_t v) {
    for (; v >= 0x80; v >>= 7) w.u8(static_cast<std::uint8_t>(v | 0x80));
    w.u8(static_cast<std::uint8_t>(v));
}
std::uint64_t number(io::ByteReader& r) {
    std::uint64_t v = 0;
    for (int shift = 0; shift < 64; shift += 7) {
        const std::uint8_t b = r.u8();
        v |= std::uint64_t{b & 0x7Fu} << shift;
        if ((b & 0x80) == 0) return v;
    }
    throw FormatError("kept runs", r.pos(), "a number of more than 64 bits");
}

}  // namespace

// ---- the switches ---------------------------------------------------------------------------------------------------

bool fp_cache_on() { return !env::flag("CB_NO_FP_CACHE"); }
bool guided_on() { return !env::flag("CB_NO_GUIDED"); }
bool concolic_on() { return !env::flag("CB_NO_CONCOLIC"); }
bool plain() { return env::flag("CB_PLAIN"); }

// ---- fingerprints kept across runs ----------------------------------------------------------------------------------

FingerprintStore store_of(base::cache::Cache& cache) {
    return FingerprintStore{
        [&cache](std::string_view key) { return compare::cache_get(cache, key); },
        [&cache](std::string_view key, const compare::Fingerprint& fp) { compare::cache_put(cache, key, fp); },
        [&cache](std::string_view key) { return cache.get(kRunsKind, key, kRunsLayout); },
        [&cache](std::string_view key, ByteView runs) { cache.put(kRunsKind, key, runs, kRunsLayout); },
    };
}

compare::Fingerprint remembered(const FingerprintStore& store, const std::optional<std::string>& key,
                                const std::function<compare::Fingerprint()>& run,
                                const std::function<bool(const compare::Fingerprint&)>& keep) {
    if (!key || !fp_cache_on() || !store.get) return run();
    if (std::optional<compare::Fingerprint> known = store.get(*key)) return *known;
    compare::Fingerprint fp = run();
    if (!fp.err && (!keep || keep(fp)) && store.put) store.put(*key, fp);
    return fp;
}

void KeptRuns::load() {
    if (loaded_) return;
    loaded_ = true;
    if (!key_ || !store_.get_runs) return;
    if (const std::optional<Bytes> kept = store_.get_runs(*key_))
        if (auto runs = decode_runs(*kept)) runs_ = std::move(*runs);
}

std::optional<compare::Fingerprint> KeptRuns::get(std::string_view input) {
    const std::lock_guard<std::mutex> guard(lock_);
    load();
    const auto it = runs_.find(input);
    return it != runs_.end() ? std::optional<compare::Fingerprint>(it->second) : std::nullopt;
}

void KeptRuns::put(std::string_view input, const compare::Fingerprint& fp) {
    const std::lock_guard<std::mutex> guard(lock_);
    load();
    runs_.insert_or_assign(std::string(input), fp);
    fresh_ = true;
}

void KeptRuns::keep() {
    const std::lock_guard<std::mutex> guard(lock_);
    if (!fresh_ || !key_ || !store_.put_runs) return;
    fresh_ = false;
    store_.put_runs(*key_, encode_runs(runs_));
}

FingerprintStore KeptRuns::store() {
    return FingerprintStore{
        [this](std::string_view input) { return get(input); },
        [this](std::string_view input, const compare::Fingerprint& fp) { put(input, fp); },
    };
}

Bytes encode_runs(const std::map<std::string, compare::Fingerprint, std::less<>>& runs) {
    io::ByteWriter head, shared;   // the runs; what they share, each piece once and named by its number
    std::map<Bytes, std::uint64_t> numbers;
    const auto piece = [&](const auto& write) {
        io::ByteWriter w;
        write(w);
        const auto [it, fresh] = numbers.try_emplace(w.take(), numbers.size());
        if (fresh) {
            number(shared, it->first.size());
            shared.bytes(it->first);
        }
        number(head, it->second);
    };
    const auto addresses = [&](const std::vector<std::int64_t>& list) {   // (ascending as a rule: the steps between them are small)
        piece([&](io::ByteWriter& w) {
            std::int64_t last = 0;
            for (const std::int64_t a : list) {
                const std::uint64_t step = static_cast<std::uint64_t>(a) - static_cast<std::uint64_t>(last);
                number(w, (step << 1) ^ (static_cast<std::int64_t>(step) < 0 ? ~std::uint64_t{0} : 0));
                last = a;
            }
        });
    };
    for (const auto& [input, fp] : runs) {
        number(head, input.size());
        head.bytes(as_bytes(input));
        piece([&](io::ByteWriter& w) { base::cache::Codec<std::vector<std::string>>::write(w, fp.deps); });
        piece([&](io::ByteWriter& w) { base::cache::Codec<std::optional<std::string>>::write(w, fp.writes); });
        addresses(fp.cov);
        addresses(fp.reach);
        compare::Fingerprint rest = fp;   // (what is left of it is short)
        rest.deps.clear();
        rest.writes.reset();
        rest.cov.clear();
        rest.reach.clear();
        piece([&](io::ByteWriter& w) { base::cache::Codec<compare::Fingerprint>::write(w, rest); });
    }
    io::ByteWriter out;
    number(out, runs.size());
    number(out, numbers.size());
    out.bytes(shared.data());
    out.bytes(head.data());
    return out.take();
}

std::optional<std::map<std::string, compare::Fingerprint, std::less<>>> decode_runs(ByteView data) {
    std::map<std::string, compare::Fingerprint, std::less<>> runs;
    try {
        io::ByteReader r(data, "kept runs");
        const std::uint64_t count = number(r), pieces = number(r);
        std::vector<ByteView> shared;
        for (std::uint64_t i = 0; i < pieces; ++i) shared.push_back(r.bytes(static_cast<std::size_t>(number(r))));
        const auto piece = [&]() -> io::ByteReader {
            const std::uint64_t n = number(r);
            if (n >= shared.size()) throw FormatError("kept runs", r.pos(), "no such piece");
            return io::ByteReader(shared[static_cast<std::size_t>(n)], "kept runs");
        };
        const auto addresses = [&] {
            io::ByteReader p = piece();
            std::vector<std::int64_t> list;
            std::uint64_t last = 0;
            while (p.remaining() != 0) {
                const std::uint64_t n = number(p);
                last += (n >> 1) ^ ((n & 1) != 0 ? ~std::uint64_t{0} : 0);
                list.push_back(static_cast<std::int64_t>(last));
            }
            return list;
        };
        for (std::uint64_t i = 0; i < count; ++i) {
            std::string input(as_text(r.bytes(static_cast<std::size_t>(number(r)))));
            io::ByteReader deps = piece(), writes = piece();
            std::vector<std::int64_t> cov = addresses(), reach = addresses();
            io::ByteReader rest = piece();
            compare::Fingerprint fp = base::cache::Codec<compare::Fingerprint>::read(rest);
            fp.deps = base::cache::Codec<std::vector<std::string>>::read(deps);
            fp.writes = base::cache::Codec<std::optional<std::string>>::read(writes);
            fp.cov = std::move(cov);
            fp.reach = std::move(reach);
            runs.emplace(std::move(input), std::move(fp));
        }
    } catch (const FormatError&) {   // damaged or short
        return std::nullopt;
    }
    return runs;
}

// ---- calls, as two builds agree on them -----------------------------------------------------------------------------

std::string call(std::string_view name, const std::optional<std::vector<std::string>>& args) {
    if (!args) return std::string(name);
    return std::format("{}({})", name, text::join(*args, ","));
}

std::vector<Called> called(const emulate::Run& run) {
    std::vector<Called> out;
    out.reserve(run.calls.size());
    for (const emulate::Call& c : run.calls) out.push_back(Called{c.name, c.args});
    return out;
}

std::vector<std::string> calls(std::span<const Called> seq, const std::function<std::string(std::int64_t)>& argument,
                               const std::function<std::string(const std::optional<std::string>&)>& name,
                               const std::function<bool(const std::optional<std::string>&)>& skip, std::optional<std::size_t> cap) {
    std::vector<std::string> out;
    for (const Called& c : seq) {
        if (skip && skip(c.name)) continue;
        if (cap && out.size() >= *cap) {
            out.emplace_back("...");
            break;
        }
        const std::string shown = name ? name(c.name) : c.name.value_or("?");
        std::optional<std::vector<std::string>> args;
        if (c.args) {
            args.emplace();
            for (std::int64_t a : *c.args) args->push_back(argument(a));
        }
        out.push_back(call(shown, args));
    }
    return out;
}

std::string argument(std::int64_t v, const ArgumentContext& context) {
    // an input of the function, when it is above `above`
    const auto own = std::find(context.inputs.begin(), context.inputs.end(), v);
    if (own != context.inputs.end() && (!context.above || v > *context.above)) {
        return std::format("a{}", own - context.inputs.begin());
    }
    if (context.small) {
        const std::int64_t signed_v = (v & 0x80000000) != 0 ? v - (std::int64_t{1} << 32) : v;
        if (-0x10000 < signed_v && signed_v < 0x10000) return std::format("{}", signed_v);
    }
    for (const std::optional<AddressRange>& range : context.frame) {
        if (range && range->contains(v)) return "S";
    }
    if (const auto* range = std::get_if<AddressRange>(&context.image)) {
        if (range->contains(v)) return "P";
    } else if (const auto* test = std::get_if<std::function<bool(std::int64_t)>>(&context.image)) {
        if (*test && (*test)(v)) return "P";
    }
    return std::format("{:x}", v);
}

// ---- memory a run left changed --------------------------------------------------------------------------------------

std::string writes(const State& state) {
    if (state.empty()) return {};
    std::string text = "[";
    bool first = true;
    for (const auto& [place, held] : state) {
        if (!first) text += ", ";
        first = false;
        text += '(';
        if (const auto* address = std::get_if<std::uint64_t>(&place)) {
            text += std::to_string(*address);
        } else {
            const TaggedPlace& tagged = std::get<TaggedPlace>(place);
            text += std::format("({}, {})", single_quoted(tagged.tag), tagged.offset);
        }
        text += ", ";
        if (const auto* byte = std::get_if<std::uint8_t>(&held)) {
            text += std::to_string(static_cast<unsigned>(*byte));
        } else {
            text += single_quoted(std::get<std::string>(held));
        }
        text += ')';
    }
    text += ']';
    const crypto::Sha1Digest digest = crypto::sha1(as_bytes(text));
    return std::format("{}:{}", state.size(), crypto::to_hex(digest).substr(0, 16));
}

State changed(const emulate::Run& run, const ChangedOptions& options) {
    State state;
    std::map<std::uint64_t, std::optional<std::uint8_t>> before;   // what each byte held before the first write to it
    std::map<Place, std::uint64_t> at;                              // the address each place was first written through
    const bool little = run.endian == emulate::Endian::Little;
    for (const emulate::MemoryWrite& w : run.writes) {
        const std::uint64_t a = w.address;
        const std::size_t n = std::min<std::size_t>(w.size, options.most);
        auto old_byte = [&](std::size_t i) -> std::optional<std::uint8_t> {
            if (!w.old) return std::nullopt;
            return byte_of(*w.old, i, n, little);
        };
        if (options.everything) {
            for (std::size_t i = 0; i < n; ++i) before.try_emplace(a + i, old_byte(i));
        }
        if (w.harness) continue;
        const Where where = options.place ? options.place(a) : Where(Place(a));
        if (std::holds_alternative<Skip>(where)) continue;
        const std::optional<std::string> token = (options.word && n == 4) ? options.word(w.value) : std::nullopt;
        for (std::size_t i = 0; i < n; ++i) {
            Place key;
            if (const auto* namer = std::get_if<ByteNamer>(&where)) {
                std::optional<Place> named = (*namer)(i);
                if (!named) continue;
                key = *named;
            } else if (const auto* first = std::get_if<Place>(&where)) {
                if (const auto* address = std::get_if<std::uint64_t>(first)) {
                    key = Place(*address + i);
                } else {
                    const TaggedPlace& tagged = std::get<TaggedPlace>(*first);
                    key = Place(TaggedPlace{tagged.tag, tagged.offset + static_cast<std::int64_t>(i)});
                }
            }
            if (!options.everything) before.try_emplace(a + i, old_byte(i));
            state.insert_or_assign(key, token ? Held(*token) : Held(byte_of(w.value, i, n, little)));
            at.try_emplace(key, a + i);
        }
    }
    State out;
    for (const auto& [place, held] : state) {
        const auto* byte = std::get_if<std::uint8_t>(&held);
        const std::optional<std::uint8_t>& was = before.at(at.at(place));
        if (!byte || !was || *byte != *was) out.emplace(place, held);   // a token, or a byte that is not what it was
    }
    return out;
}

std::optional<std::string> left(const emulate::Run& run, const ChangedOptions& options) {
    if (run.capped) return std::nullopt;
    return writes(changed(run, options));
}

// ---- from a run to a fingerprint ------------------------------------------------------------------------------------

compare::Fingerprint fingerprint(const emulate::Run& run, std::vector<std::string> deps, FingerprintParts parts) {
    const std::string how = run.ended();
    const bool done = how == compare::kExitReturned;
    compare::Fingerprint fp;
    fp.ret = parts.ret;
    fp.exit = how;
    fp.truncated = run.truncated;
    fp.deps = std::move(deps);
    fp.writes = std::move(parts.writes);
    if (done) {
        fp.pop = run.stack;
        fp.saved = parts.saved;
    }
    fp.cov = std::move(parts.cov);
    fp.reach = std::move(parts.reach);
    fp.steps = parts.steps;
    return fp;
}

// ---- inputs ---------------------------------------------------------------------------------------------------------

std::vector<std::uint64_t> counting(std::size_t n, std::uint64_t first, std::uint64_t step) {
    std::vector<std::uint64_t> out;
    out.reserve(n);
    for (std::size_t i = 0; i < n; ++i) out.push_back(first + step * i);
    return out;
}

std::vector<std::uint64_t> descending(std::size_t n, std::uint64_t top) {
    std::vector<std::uint64_t> out;
    out.reserve(n);
    for (std::size_t i = 0; i < n; ++i) out.push_back(top - i);
    return out;
}

std::vector<std::uint64_t> alternating(std::size_t n, const Pattern& even, const Pattern& odd) {
    auto at = [](const Pattern& p, std::size_t i) {
        return std::holds_alternative<std::uint64_t>(p) ? std::get<std::uint64_t>(p) : std::get<1>(p)(i);
    };
    std::vector<std::uint64_t> out;
    out.reserve(n);
    for (std::size_t i = 0; i < n; ++i) out.push_back(i % 2 == 0 ? at(even, i) : at(odd, i));
    return out;
}

std::vector<guided::Input> guided(const guided::Run& run, std::span<const guided::Input> seeds, std::uint64_t seed,
                                  guided::Machine machine) {
    if (!guided_on()) return {};
    guided::Options options;
    options.budget = kGuidedBudget;
    options.keep = kMaxGuided;
    options.seed = seed;
    options.machine = machine;
    return guided::guided_inputs(run, seeds, options);
}

std::vector<std::string> path_limits(const concolic::Stats* got) {
    if (got == nullptr) return {};
    std::vector<std::string> out{std::format("paths={}", got->paths)};
    if (got->complete) out.emplace_back("paths-all");
    return out;
}

// ---- the verdict ----------------------------------------------------------------------------------------------------

store::Judgement judged(const std::function<store::Judgement()>& compare_one) {
    // One function must not sink the rest: this is an isolation boundary, the failure becomes the function's verdict.
    try {
        return compare_one();
    } catch (const NotFoundError&) {
        throw;
    } catch (const OutOfTime&) {
        return store::Judgement{store::Verdict::Inconclusive, std::string(kOutOfTime), {}, {}};
    } catch (const Error& e) {
        return store::Judgement{store::Verdict::Inconclusive, std::format("judge: {}", e.kind()), {}, {}};
    } catch (const std::exception&) {
        return store::Judgement{store::Verdict::Inconclusive, "judge: Exception", {}, {}};
    }
}

bool is_out_of_time(const store::Judgement& made) { return made.verdict == store::Verdict::Inconclusive && made.reason == kOutOfTime; }

}  // namespace cb::verify::lane_common
