#include "verify/reconstruct.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <format>
#include <mutex>
#include <unordered_set>

#include "core/bytes.hpp"
#include "core/crypto.hpp"
#include "core/env.hpp"
#include "core/error.hpp"
#include "core/log.hpp"
#include "core/text.hpp"
#include "jobs/pool.hpp"
#include "jobs/workers.hpp"
#include "platforms/package.hpp"

namespace cb::verify::reconstruct {

namespace {

using Clock = std::chrono::steady_clock;

double seconds_since(Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); }

constexpr bool is_word_byte(char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_'; }
constexpr bool starts_word(char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_'; }

// Every identifier-shaped run in `text`, found the way a scan for [A-Za-z_]\w* finds them: a digit is not the start of
// one, but a letter inside a number is ("0x1f" holds "x1f").
template <class Each>
void for_each_identifier(std::string_view text, Each&& each) {
    std::size_t i = 0;
    while (i < text.size()) {
        if (!starts_word(text[i])) {
            ++i;
            continue;
        }
        std::size_t end = i + 1;
        while (end < text.size() && is_word_byte(text[end]))
            ++end;
        each(text.substr(i, end - i));
        i = end;
    }
}

// Every maximal run of word bytes of `text` that is an identifier and is followed (after blanks) by "(": the names a text calls.
template <class Each>
void for_each_called_name(std::string_view text, Each&& each) {
    std::size_t i = 0;
    while (i < text.size()) {
        if (!is_word_byte(text[i])) {
            ++i;
            continue;
        }
        std::size_t end = i + 1;
        while (end < text.size() && is_word_byte(text[end]))
            ++end;
        std::size_t after = end;
        while (after < text.size() && (text[after] == ' ' || text[after] == '\t' || text[after] == '\n' || text[after] == '\r' ||
                                       text[after] == '\f' || text[after] == '\v'))
            ++after;
        if (starts_word(text[i]) && after < text.size() && text[after] == '(')
            each(text.substr(i, end - i));
        i = end;
    }
}

// The text of a function after its first "{" (all of it when it has none): what the function does, not its declaration.
std::string_view body_of(std::string_view text) {
    const std::size_t brace = text.find('{');
    return brace == std::string_view::npos ? text : text.substr(brace + 1);
}

std::string hex_sha1(std::string_view text) { return crypto::to_hex(crypto::sha1(as_bytes(text))); }

std::string module_name(const std::filesystem::path& module_path) {
    std::filesystem::path p = module_path.lexically_normal();
    if (!p.has_filename())
        p = p.parent_path();
    return text::lower(p.filename().generic_string());
}

const std::string_view kNul("\0", 1);

}  // namespace

// ---- Kinds -------------------------------------------------------------------------------------------------------------

void Kinds::add(std::shared_ptr<const lanes::Kind> kind, KindTraits traits) {
    ++generation_;
    for (Entry& e : entries_) {
        if (e.kind->name() == kind->name()) {
            e = Entry{std::move(kind), std::move(traits)};
            return;
        }
    }
    entries_.push_back(Entry{std::move(kind), std::move(traits)});
}

const lanes::Kind* Kinds::find(std::string_view name) const {
    for (const Entry& e : entries_)
        if (e.kind->name() == name)
            return e.kind.get();
    return nullptr;
}

const KindTraits& Kinds::traits(std::string_view name) const {
    static const KindTraits kDefaults;
    for (const Entry& e : entries_)
        if (e.kind->name() == name)
            return e.traits;
    return kDefaults;
}

std::vector<std::string> Kinds::names() const {
    std::vector<std::string> out;
    out.reserve(entries_.size());
    for (const Entry& e : entries_)
        out.push_back(e.kind->name());
    return out;
}

// ---- identity ----------------------------------------------------------------------------------------------------------

std::optional<std::string> Reconstructor::kind_name(const std::filesystem::path& module_path) const {
    if (!services_.kind_of_file)
        return std::nullopt;
    return services_.kind_of_file(module_path);
}

const lanes::Kind& Reconstructor::kind_of(const std::filesystem::path& module_path) const {
    const std::optional<std::string> name = kind_name(module_path);
    if (!name)
        throw UsageError(std::format("{}: no way to reconstruct this kind of file yet", module_path.filename().generic_string()));
    const lanes::Kind* kind = services_.kinds.find(*name);
    if (!kind)
        throw UsageError(std::format("{}: no lane is registered for {} files", module_path.filename().generic_string(), *name));
    return *kind;
}

std::string Reconstructor::module_sha(std::string_view kind, const std::filesystem::path& module_path) const {
    const KindTraits& traits = services_.kinds.traits(kind);
    std::optional<std::string> sha;
    if (traits.sha)
        sha = traits.sha(module_path);
    else if (services_.content_sha)
        sha = services_.content_sha(module_path);
    return sha.value_or("");
}

std::map<std::string, std::optional<std::string>> digests_of(const Kinds& kinds) {
    std::map<std::string, std::optional<std::string>> out;
    for (const std::string& name : kinds.names()) {
        // A lane whose tools are not set up here has no digest: its modules are not measured, which is not an error.
        try {
            out[name] = kinds.find(name)->profile({}).digest;
        } catch (const Error& e) {   // isolation boundary: one lane of the set
            log::debug(std::format("reconstruct: no verifier profile for {} files: {}", name, e.what()));
            out[name] = std::nullopt;
        }
    }
    return out;
}

std::map<std::string, std::optional<std::string>> Reconstructor::digests() const {
    if (digests_generation_ != services_.kinds.generation()) {
        digests_ = digests_of(services_.kinds);
        digests_generation_ = services_.kinds.generation();
    }
    return digests_;
}

Identity Reconstructor::identity(const std::filesystem::path& module_path) const {
    const lanes::Kind& kind = kind_of(module_path);
    return Identity{.sha = module_sha(kind.name(), module_path), .profile = kind.profile(module_path).digest};
}

std::optional<Identity> Reconstructor::try_identity(const std::filesystem::path& module_path) const {
    const std::optional<std::string> name = kind_name(module_path);
    if (!name)
        return std::nullopt;
    const lanes::Kind* kind = services_.kinds.find(*name);
    if (!kind)
        return std::nullopt;
    try {
        return Identity{.sha = module_sha(*name, module_path), .profile = kind->profile(module_path).digest};
    } catch (const Error& e) {   // the lane's tools are not set up: no identity (see header)
        log::debug(std::format("reconstruct: no identity for {}: {}", module_path.generic_string(), e.what()));
        return std::nullopt;
    }
}

std::function<std::optional<std::string>(const std::filesystem::path&)> platform_kind(const platforms::Registry& registry) {
    return [&registry](const std::filesystem::path& path) -> std::optional<std::string> {
        const platforms::Platform* platform = registry.identify(path);
        if (platform && platform->lane)
            return platform->name;
        return std::nullopt;
    };
}

// ---- signatures --------------------------------------------------------------------------------------------------------

std::set<std::string> reaches(const std::unordered_map<std::string, std::string>& texts, std::span<const std::string> built,
                              const std::set<std::string>& dropped) {
    if (dropped.empty())
        return {};
    const std::set<std::string_view> in_built(built.begin(), built.end());
    // calls[n]: the functions of the build that n's text calls
    std::unordered_map<std::string_view, std::vector<std::string_view>> calls;   // lookup only
    std::set<std::string_view> tainted;                                          // those that call a dropped function directly
    for (const std::string& n : built) {
        const std::string& text = texts.at(n);
        std::vector<std::string_view>& mine = calls[n];
        for_each_called_name(text, [&](std::string_view callee) {
            if (in_built.contains(callee))
                mine.push_back(callee);
        });
        bool direct = false;
        for_each_called_name(body_of(text), [&](std::string_view callee) { direct = direct || dropped.contains(std::string(callee)); });
        if (direct)
            tainted.insert(n);
    }
    // whatever calls a tainted function is tainted
    for (bool grew = true; grew;) {
        grew = false;
        for (const std::string& n : built) {
            if (tainted.contains(n))
                continue;
            for (std::string_view callee : calls[n]) {
                if (tainted.contains(callee)) {
                    tainted.insert(n);
                    grew = true;
                    break;
                }
            }
        }
    }
    return std::set<std::string>(tainted.begin(), tainted.end());
}

std::map<std::string, std::string> signatures(const lanes::Prepared& prepared, std::string_view whole,
                                              const std::map<std::string, std::string>* own) {
    const auto& texts = prepared.texts;
    if (texts.empty() || prepared.header.empty()) {
        std::map<std::string, std::string> out;
        for (const std::string& n : prepared.order)
            out[n] = std::string(whole);
        return out;
    }

    // The functions in the order the preparation gives them (by address), then any text it holds that it did not order.
    std::vector<std::string> names;
    names.reserve(texts.size());
    std::set<std::string_view> listed;
    for (const std::string& n : prepared.order)
        if (texts.contains(n) && listed.insert(n).second)
            names.push_back(n);
    {
        std::vector<std::string> rest;
        for (const auto& [n, _] : texts)
            if (!listed.contains(n))
                rest.push_back(n);
        std::sort(rest.begin(), rest.end());
        names.insert(names.end(), rest.begin(), rest.end());
    }

    // calls[n]: the functions of the module that n's text mentions, but n, sorted
    std::unordered_map<std::string_view, std::vector<std::string_view>> calls;   // lookup only
    std::unordered_set<std::string_view> is_function;                           // the names with a text
    for (const std::string& n : names)
        is_function.insert(n);
    for (const std::string& n : names) {
        std::set<std::string_view> found;
        for_each_identifier(texts.at(n), [&](std::string_view word) {
            if (word != n && is_function.contains(word))
                found.insert(*is_function.find(word));
        });
        calls[n].assign(found.begin(), found.end());
    }

    // The strongly connected groups (Tarjan, without recursion: call chains are long), callees first.
    std::unordered_map<std::string_view, std::size_t> index, low, group;   // lookup only
    std::set<std::string_view> on_stack;
    std::vector<std::string_view> stack;
    std::vector<std::vector<std::string_view>> groups;   // members in the order the walk popped them
    std::size_t counter = 0;
    for (const std::string& root : names) {
        if (index.contains(root))
            continue;
        std::vector<std::pair<std::string_view, std::size_t>> work{{root, 0}};
        while (!work.empty()) {
            auto [n, i] = work.back();
            work.pop_back();
            if (i == 0) {
                index[n] = low[n] = counter++;
                stack.push_back(n);
                on_stack.insert(n);
            }
            const std::vector<std::string_view>& callees = calls[n];
            bool descended = false;
            for (std::size_t j = i; j < callees.size(); ++j) {
                const std::string_view c = callees[j];
                if (!index.contains(c)) {
                    work.emplace_back(n, j + 1);
                    work.emplace_back(c, 0);
                    descended = true;
                    break;
                }
                if (on_stack.contains(c))
                    low[n] = std::min(low[n], index[c]);
            }
            if (descended)
                continue;
            if (low[n] == index[n]) {
                std::vector<std::string_view> members;
                for (;;) {
                    const std::string_view x = stack.back();
                    stack.pop_back();
                    on_stack.erase(x);
                    members.push_back(x);
                    if (x == n)
                        break;
                }
                groups.push_back(members);
                for (std::string_view x : members)
                    group[x] = groups.size() - 1;
            }
            if (!work.empty()) {
                const std::string_view parent = work.back().first;
                low[parent] = std::min(low[parent], low[n]);
            }
        }
    }

    const std::string base = own ? "built" : hex_sha1(prepared.header);
    // Of what was built, a function is its key: the name it was given is not in its code.
    const auto called = [&](std::string_view x) -> std::string {
        if (!own) return std::string(x);
        const auto key = prepared.key.find(std::string(x));
        return key == prepared.key.end() ? std::string(x) : key->second;
    };
    std::vector<std::string> signature_of;   // by group
    std::map<std::string, std::string> out;
    for (std::size_t g = 0; g < groups.size(); ++g) {   // callees come before their callers
        crypto::Hasher h(crypto::Hasher::Algorithm::Sha1);
        h.update(as_bytes(base));
        std::vector<std::string_view> members = groups[g];
        std::sort(members.begin(), members.end(), [&](std::string_view a, std::string_view b) { return called(a) < called(b); });
        for (std::string_view x : members) {
            std::string body;
            if (own) {
                const auto it = own->find(std::string(x));
                body = it == own->end() ? "absent" : it->second;
            } else {
                body = texts.at(std::string(x));
            }
            const std::string name = called(x);
            h.update(as_bytes(name));
            h.update(as_bytes(kNul));
            h.update(as_bytes(body));
            h.update(as_bytes(kNul));
        }
        std::set<std::size_t> others;   // the groups these call, in group order
        for (std::string_view x : members)
            for (std::string_view c : calls[x])
                others.insert(group[c]);
        others.erase(g);
        std::vector<std::string> reached;
        for (std::size_t other : others)
            reached.push_back(signature_of[other]);
        if (own)
            std::sort(reached.begin(), reached.end());   // (the groups' order is that of the names)
        for (const std::string& s : reached)
            h.update(as_bytes(s));
        signature_of.push_back(crypto::to_hex(h.finish()));
        for (std::string_view x : members)
            out[std::string(x)] = signature_of.back();
    }
    return out;
}

namespace {
constexpr std::string_view kAnywhere = "any:", kHere = "here:";
}

std::map<std::string, std::string> built_signatures(const lanes::Prepared& prepared, const lanes::Built& built) {
    std::map<std::string, std::string> out;
    if (built.objects.empty())
        return out;
    const std::map<std::string, std::string> code = signatures(prepared, {}, &built.objects);
    for (const std::string& n : built.items) {
        const auto c = code.find(n);
        if (c == code.end() || !built.objects.contains(n))
            continue;
        const auto footprint = built.footprints.find(n);
        out[n] = footprint == built.footprints.end() ? std::string(kHere) + c->second : std::string(kAnywhere) + hex_sha1(c->second + footprint->second);
    }
    return out;
}

bool holds_anywhere(std::string_view built_signature) { return built_signature.starts_with(kAnywhere); }

// ---- a run -------------------------------------------------------------------------------------------------------------

std::string Outcome::line() const {
    std::string parts;
    for (const store::Class c : store::kClassScored) {
        const auto it = scores.find(c);
        if (it == scores.end() || it->second == 0)
            continue;
        if (!parts.empty())
            parts += ", ";
        parts += std::format("{} {}", title(c), it->second);
    }
    return std::format("{}: {} functions, {} judged now{}: {}  ({:.0f}s: decompile {:.0f}, build {:.0f}, judge {:.0f})", name, functions, judged,
                       kept ? std::format(", {} kept (same code)", kept) : std::string(), parts, seconds, decompile_seconds, build_seconds,
                       judge_seconds);
}

namespace {

// One function's row as record_many takes it.
store::Record row(std::string addr, std::string sig, std::string name, std::optional<std::string> source, store::Verdict verdict, std::string reason,
                   std::string limits = {}, std::string detail = {}, std::optional<std::string> problem = std::nullopt) {
    store::Record r;
    r.addr = std::move(addr);
    r.sig = std::move(sig);
    r.name = std::move(name);
    r.source = std::move(source);
    r.verdict = std::string(word(verdict));
    r.reason = std::move(reason);
    r.limits = std::move(limits);
    r.detail = std::move(detail);
    r.problem = std::move(problem);
    return r;
}

// The weak limits a good verdict gets when a function it calls was a stand-in: its own, and "stub-callee", sorted.
std::string with_stub_callee(std::vector<std::string> limits) {
    limits.push_back(std::string(store::word(store::WeakLimit::StubCallee)));
    std::sort(limits.begin(), limits.end());
    limits.erase(std::unique(limits.begin(), limits.end()), limits.end());
    return text::join(limits, ",");
}

}  // namespace

// ---- a module made, written down ----------------------------------------------------------------------------------------

std::string Made::written() const {
    jobs::TokenWriter out;
    const auto pairs = [&out](const auto& map) {
        out.integer(static_cast<std::int64_t>(map.size()));
        for (const auto& [name, value] : map)
            out.text(name).text(value);
    };
    const auto names = [&out](const std::vector<std::string>& list) {
        out.integer(static_cast<std::int64_t>(list.size()));
        for (const std::string& name : list)
            out.text(name);
    };
    out.text(kind).text(profile).text(source->header).text(source->sig);
    names(source->order);
    names(source->all_keys);
    pairs(source->key);
    pairs(source->texts);
    pairs(signatures);
    out.integer(identified ? static_cast<std::int64_t>(identified->size()) : -1);
    if (identified)
        for (const auto& [key, known] : *identified)
            out.text(key).text(known.first).text(known.second);
    out.integer(was_built ? 1 : 0);
    names(built.items);
    pairs(built.missing);
    out.text(built.handed);
    pairs(built_signatures);
    out.integer(static_cast<std::int64_t>(decompile_seconds * 1000)).integer(static_cast<std::int64_t>(build_seconds * 1000));
    return out.str();
}

Made Made::read(std::string_view text) {
    jobs::TokenReader in(text);
    const auto pairs = [&in](auto& map) {
        for (std::int64_t n = in.integer(); n > 0; --n) {
            std::string name = in.text();
            map.insert_or_assign(std::move(name), in.text());
        }
    };
    const auto names = [&in](std::vector<std::string>& list) {
        for (std::int64_t n = in.integer(); n > 0; --n)
            list.push_back(in.text());
    };
    Made made;
    const auto source = std::make_shared<lanes::Prepared>();
    made.kind = in.text();
    made.profile = in.text();
    source->header = in.text();
    source->sig = in.text();
    names(source->order);
    names(source->all_keys);
    pairs(source->key);
    pairs(source->texts);
    made.source = source;
    pairs(made.signatures);
    if (std::int64_t n = in.integer(); n >= 0) {
        made.identified.emplace();
        for (; n > 0; --n) {
            const std::string key = in.text();
            std::string name = in.text();
            (*made.identified)[key] = {std::move(name), in.text()};
        }
    }
    made.was_built = in.integer() != 0;
    names(made.built.items);
    pairs(made.built.missing);
    made.built.handed = in.text();
    pairs(made.built_signatures);
    made.decompile_seconds = static_cast<double>(in.integer()) / 1000;
    made.build_seconds = static_cast<double>(in.integer()) / 1000;
    return made;
}

// ---- a run -------------------------------------------------------------------------------------------------------------

namespace {

// The functions with no verdict for the text they have now.
std::vector<std::string> without_verdict(const lanes::Prepared& m, const std::map<std::string, std::string>& sig,
                                         const std::map<std::string, store::Candidate>& known) {
    std::vector<std::string> fresh;
    for (const std::string& n : m.order) {
        const auto key = m.key.find(n);
        if (key == m.key.end())
            continue;
        const auto had = known.find(key->second);
        if (had == known.end() || had->second.sig != sig.at(n))
            fresh.push_back(n);
    }
    return fresh;
}

}  // namespace

void Reconstructor::tell(Step step, std::size_t done, std::size_t total) const {
    if (!services_.progress)
        return;
    const std::lock_guard hold(telling_);
    services_.progress(step, done, total);
}

Outcome Reconstructor::run(const std::filesystem::path& module_path) const {
    Made made = make(module_path);
    if (services_.judge_program && made.was_built)   // (nothing built: nothing to judge, and no match to record)
        return services_.judge_program(module_path, made, services_);
    return judge(module_path, std::move(made));
}

Made Reconstructor::make(const std::filesystem::path& module_path) const {
    const auto started = Clock::now();
    const lanes::Kind& kind = kind_of(module_path);
    const KindTraits& traits = services_.kinds.traits(kind.name());
    const std::filesystem::path work = services_.scratch / "reconstruct" / kind.name() / module_name(module_path);

    tell(Step::Preparing, 0, 0);
    Made made{.kind = kind.name(), .profile = kind.profile(module_path).digest, .source = kind.prepare(module_path, work)};
    const lanes::Prepared& m = *made.source;
    made.decompile_seconds = seconds_since(started);

    if (traits.per_function) {
        made.signatures = signatures(m, m.sig);
    } else {
        for (const std::string& n : m.order)
            made.signatures[n] = m.sig;
    }
    if (traits.identifies_library && services_.identify)
        made.identified = services_.identify(module_path);

    const std::size_t fresh =
        without_verdict(m, made.signatures, services_.store.judged(module_sha(kind.name(), module_path), made.profile, kSource)).size();
    if (fresh == 0)
        return made;
    if (services_.stop && services_.stop())
        throw Stopped();
    tell(Step::Building, 0, fresh);
    const auto build_started = Clock::now();
    made.built = kind.build(m, module_path, work);
    made.was_built = true;
    if (traits.per_function)
        made.built_signatures = built_signatures(m, made.built);
    made.build_seconds = seconds_since(build_started);
    return made;
}

Outcome Reconstructor::judge(const std::filesystem::path& module_path, Made made) const {
    const auto started = Clock::now();
    const lanes::Kind& kind = kind_of(module_path);
    const KindTraits& traits = services_.kinds.traits(kind.name());
    store::FunctionStore& store = services_.store;
    const std::string sha = module_sha(kind.name(), module_path);
    const lanes::Profile profile = kind.profile(module_path);
    const std::string name = module_name(module_path);
    if (made.kind != kind.name() || made.profile != profile.digest)
        throw UsageError(std::format("{}: was built with other settings or another compiler than those of this program: build it again (built as {} {}, judged here as {} {})", name, made.kind, made.profile,
                                     kind.name(), profile.digest));
    const lanes::Prepared& m = *made.source;
    const std::map<std::string, std::string>& sig = made.signatures;

    std::atomic<bool> stopped = false;
    const auto stopping = [&] {
        if (!stopped && services_.stop && services_.stop())
            stopped = true;
        return stopped.load();
    };

    store.add_module(sha, name, module_path.generic_string(), kind.name());
    store.add_profile(profile.digest, profile.settings);
    store.set_functions(sha, m.all_keys);
    store.put_text(sha, kSource, "header", m.header);
    if (made.identified)
        store.set_identified(sha, *made.identified);

    std::vector<store::Record> rows;
    {
        std::set<std::string_view> have;
        for (const auto& [_, k] : m.key)
            have.insert(k);
        for (const std::string& k : m.all_keys)
            if (!have.contains(k))
                rows.push_back(row(k, "-", "", std::nullopt, store::Verdict::NoSource, "the decompiler produced nothing for this function", {}, {}, "none"));
    }

    std::vector<std::string> fresh;
    std::size_t carried = 0;
    std::map<std::string, std::string> reached_on, shared;   // {address: what its verdict was reached on}, {that: address} where it holds for any program
    if (made.was_built) {
        fresh = without_verdict(m, sig, store.judged(sha, profile.digest, kSource));
        lanes::Built& built = made.built;
        if (!built.judge && !built.items.empty())   // (made in another process)
            built.judge = kind.reopen(built.handed, module_path).judge;
        const std::set<std::string_view> in_build(built.items.begin(), built.items.end());

        // What was built, per function: its own object code and that of everything it reaches, and what of the original it is run beside
        // (built_signatures). A function for which all of that is the same as when a verdict was reached -- its text changed to no effect on
        // the code, a function it calls was given another name, or it is in another version of the program and untouched there -- is the
        // same function to a judge that runs code: its verdict is kept.
        const std::map<std::string, std::string>& built_now = made.built_signatures;
        if (!built_now.empty()) {
            // a module's verdicts under these settings, by address, and what each was reached on
            struct Reached {
                std::map<std::string, std::optional<std::string>> on;
                std::map<std::string, store::Candidate> had;
            };
            std::map<std::string, Reached> of_module;
            const auto reached = [&](const std::string& module, const std::string& addr, const std::string& on) -> const store::Candidate* {
                const auto [at, first] = of_module.try_emplace(module);
                if (first) {
                    at->second.on = store.built(module, profile.digest);
                    for (store::Candidate& c : store.candidates(module, profile.digest, kSource))
                        if (c.verdict)
                            at->second.had[c.addr] = std::move(c);
                }
                const auto b = at->second.on.find(addr);
                const auto c = at->second.had.find(addr);
                if (b == at->second.on.end() || !b->second || *b->second != on || c == at->second.had.end())
                    return nullptr;
                const std::optional<store::Verdict> v = store::parse_verdict(*c->second.verdict);
                return !v || v == store::Verdict::NoCompile || v == store::Verdict::NoSource || c->second.reason == store::not_run().reason ? nullptr : &c->second;
            };
            std::vector<std::string> elsewhere;
            for (const std::string& n : fresh)
                if (const auto now = built_now.find(n); now != built_now.end() && holds_anywhere(now->second))
                    elsewhere.push_back(now->second);
            const auto places = store.same_built(profile.digest, elsewhere, sha);
            std::set<std::string> keep;
            for (const std::string& n : fresh) {
                const std::string& k = m.key.at(n);
                const auto now = built_now.find(n);
                if (!in_build.contains(n) || now == built_now.end())
                    continue;
                const store::Candidate* c = reached(sha, k, now->second);
                if (c == nullptr)
                    if (const auto place = places.find(now->second); place != places.end()) {
                        c = reached(place->second.module, place->second.addr, now->second);
                        if (c != nullptr)
                            shared[now->second] = k;
                    }
                if (c == nullptr)
                    continue;
                reached_on[k] = now->second;
                store::Record r;
                r.addr = k;
                r.sig = sig.at(n);
                r.name = n;
                r.source = m.texts.at(n);
                r.verdict = c->verdict;
                r.reason = c->reason;
                r.limits = c->limits;
                r.detail = c->detail;
                rows.push_back(std::move(r));
                keep.insert(n);
            }
            carried = keep.size();
            std::erase_if(fresh, [&](const std::string& n) { return keep.contains(n); });
            // (what the others' verdicts were reached on is said once they are recorded: a run that ends before that leaves nothing to keep)
            std::map<std::string, std::string> not_yet;
            for (const std::string& n : fresh)
                not_yet[m.key.at(n)] = "";
            store.set_built(sha, profile.digest, not_yet);
        }

        std::set<std::string> dropped;
        for (const auto& [n, _] : built.missing)
            dropped.insert(n);
        const std::set<std::string> tainted = built.calls_original ? std::set<std::string>() : reaches(m.texts, built.items, dropped);

        for (const std::string& n : fresh) {
            if (in_build.contains(n))
                continue;
            const auto why = built.missing.find(n);
            rows.push_back(row(m.key.at(n), sig.at(n), n, m.texts.at(n), store::Verdict::NoCompile,
                               why == built.missing.end() || why->second.empty() ? "not in the build" : why->second, {}, {}, "compile"));
        }

        std::vector<std::string> to_judge;
        for (const std::string& n : fresh)
            if (in_build.contains(n))
                to_judge.push_back(n);
        // (a few of them, to see what a change did to those: nothing is recorded)
        const std::optional<std::string> only = env::get("CB_JUDGE_ONLY");
        if (only)
            for (const auto& [n, why] : built.missing) cb::err("{}: not built: {}\n", n, why);
        if (only)
            std::erase_if(to_judge, [&, chosen = text::split(*only, ',')](const std::string& n) { return std::ranges::find(chosen, std::string_view(n)) == chosen.end(); });
        if (stopping())
            throw Stopped();
        tell(Step::Judging, 0, to_judge.size());
        const auto judge_all = [&](const lanes::Built& with, const std::vector<std::string>& those, bool telling) {
            if (services_.judge_batch)
                if (auto batch = services_.judge_batch({kind, with, those, module_path}))
                    return std::move(*batch);
            std::map<std::string, store::Judgement> verdicts;
            // One function's judge failing alone is that function's "not run"; the others go on.
            std::atomic<std::size_t> finished = 0;
            const auto judge_one = [&](const std::string& n) {
                if (stopping())
                    return store::not_run();   // (nothing is recorded: the run leaves by Stopped below)
                store::Judgement j;
                try {
                    j = with.judge(n);
                } catch (const std::exception& e) {   // isolation boundary: one function of a batch
                    log::warn(std::format("reconstruct: judging {} in {} failed: {}", n, name, e.what()));
                    j = store::not_run();
                }
                if (telling)
                    tell(Step::Judging, ++finished, those.size());
                return j;
            };
            if (services_.judge_threads <= 1) {
                for (const std::string& n : those)
                    verdicts.emplace(n, judge_one(n));
            } else {
                const std::vector<store::Judgement> answers = jobs::threads(those, judge_one, services_.judge_threads);
                for (std::size_t i = 0; i < those.size(); ++i)
                    verdicts.emplace(those[i], answers[i]);
            }
            return verdicts;
        };
        std::map<std::string, store::Judgement> judged = judge_all(built, to_judge, true);

        // A function found different may be right, and call one whose C is wrong. Where the program is put together that one is not C: those that
        // reach one are judged again with the calls of all that differ going to the original's.
        std::set<std::string> beside_originals;   // found right that way
        std::set<std::string> different;
        for (const auto& [n, j] : judged)
            if (j.verdict == store::Verdict::Divergent)
                different.insert(n);
        // (nor is one with an exception frame its C has no words for ever C there: it says a pointer nobody gave, and what it does with it is chance)
        std::set<std::string> frames;
        for (const std::string& n : built.items)
            if (const auto text = m.texts.find(n); text != m.texts.end() && text->second.find("unaff_FS_OFFSET") != std::string::npos)
                frames.insert(n);
        if ((!different.empty() || !frames.empty()) && !stopped) {
            std::map<std::string, std::string> name_of;   // (those judged before count too)
            for (const std::string& n : built.items)
                name_of[m.key.at(n)] = n;
            for (const store::Candidate& c : store.candidates(sha, profile.digest, kSource))
                if (const auto n = name_of.find(c.addr); n != name_of.end() && !judged.contains(n->second) && c.verdict == store::word(store::Verdict::Divergent))
                    different.insert(n->second);
            for (const store::Record& r : rows)
                if (const auto n = name_of.find(r.addr); n != name_of.end() && !judged.contains(n->second) && r.verdict == store::word(store::Verdict::Divergent))
                    different.insert(n->second);
            const std::set<std::string> reach_frame = reaches(m.texts, built.items, frames);
            const auto little_ran = [&](const std::string& n) {
                const auto j = judged.find(n);
                return j != judged.end() && std::ranges::find(j->second.limits, "low-coverage") != j->second.limits.end();
            };
            std::set<std::string> not_c = different;
            not_c.insert(frames.begin(), frames.end());
            const std::set<std::string> reach_one = reaches(m.texts, built.items, not_c);
            std::vector<std::string> again;
            for (const std::string& n : to_judge)
                if (!frames.contains(n) && ((different.contains(n) && reach_one.contains(n)) || (reach_frame.contains(n) && little_ran(n))))
                    again.push_back(n);
            if (!again.empty())
                if (const std::optional<lanes::Built> beside = kind.with_originals(built, not_c, module_path))
                    for (auto& [n, j] : judge_all(*beside, again, false))
                        if (store::is_good(j.verdict)) {
                            judged[n] = std::move(j);
                            beside_originals.insert(n);
                        }
        }
        if (only)
            for (const auto& [n, j] : judged)
                cb::err("{}: {} {} {}\n", n, store::word(j.verdict), j.reason, j.detail);
        if (stopped || only)
            throw Stopped();
        tell(Step::Judging, to_judge.size(), to_judge.size());
        for (const std::string& n : to_judge) {
            const auto got = judged.find(n);
            const store::Judgement j = got == judged.end() ? store::not_run() : got->second;
            const std::string limits = (tainted.contains(n) || beside_originals.contains(n)) && store::is_good(j.verdict) ? with_stub_callee(j.limits) : j.limits_joined();
            rows.push_back(row(m.key.at(n), sig.at(n), n, m.texts.at(n), j.verdict, j.reason, limits, j.detail));
            if (const auto now = built_now.find(n); now != built_now.end() && j.reason != store::not_run().reason) {
                reached_on[m.key.at(n)] = now->second;
                if (j.within && holds_anywhere(now->second))
                    shared[now->second] = m.key.at(n);
            }
        }
    }

    store.record_many(sha, kSource, traits.source_rev.value_or(services_.decompiler_rev), profile.digest, rows);
    store.set_built(sha, profile.digest, reached_on);
    store.share_built(sha, profile.digest, shared);

    Outcome out{.sha = sha, .profile = profile.digest, .name = name};
    out.functions = m.all_keys.size();
    out.judged = fresh.size();
    out.kept = carried;
    out.scores = store.scores(profile.digest, sha);
    out.decompile_seconds = made.decompile_seconds;
    out.build_seconds = made.build_seconds;
    out.judge_seconds = made.was_built ? seconds_since(started) : 0;
    out.seconds = made.decompile_seconds + made.build_seconds + seconds_since(started);
    if (services_.log)
        services_.log(out.line());
    return out;
}

}  // namespace cb::verify::reconstruct
