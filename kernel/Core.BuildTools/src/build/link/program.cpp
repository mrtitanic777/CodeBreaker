#include "build/link/program.hpp"

#include <algorithm>
#include <cctype>
#include <format>
#include <utility>

#include "build/link/fault.hpp"

namespace cb::build::linking {
namespace {

constexpr int kRedefined = 1027, kNoClass = 1047, kNoSegment = 1046;    // warnings
constexpr std::string_view kDataGroup = "DGROUP";

std::string upper(std::string_view s) {
    std::string out(s);
    std::ranges::transform(out, out.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return out;
}
constexpr std::uint32_t up_to(std::uint32_t v, std::uint32_t unit) { return (v + unit - 1) / unit * unit; }

bool is_code(std::string_view class_name) { return upper(class_name).ends_with("CODE"); }

}  // namespace

Program::Program(Plan plan, std::vector<ObjectModule> modules, const FindModule& find, Say warn) : plan_(std::move(plan)), warn_(std::move(warn)), modules_(std::move(modules)) {
    for (const ImportedName& i : plan_.imports) {
        Symbol& s = symbols_[key(i.name)];
        s.name = i.name;
        s.import = &i;
    }
    for (std::size_t m = 0; m < modules_.size(); ++m) define(m);
    for (std::size_t m = 0; m < modules_.size(); ++m) ask(m);
    resolve(find);
    make_commons();
    combine();
    put_in_order();
    load();
}

std::string Program::key(const std::string& name) const { return plan_.is_case_exact ? name : upper(name); }

const Symbol* Program::symbol(const std::string& name) const {
    const auto at = symbols_.find(key(name));
    return at == symbols_.end() ? nullptr : &at->second;
}

void Program::define(std::size_t m) {
    const ObjectModule& module = modules_[m];
    for (const PublicName& p : module.publics) {
        if (p.is_local) continue;
        Symbol& s = symbols_[key(p.name)];
        if (s.place) {
            warn_(kRedefined, std::format("redefinition of {} ignored", p.name));
            continue;
        }
        s.name = p.name;
        s.place = Symbol::Place{m, p.segment, p.offset};
        s.import = nullptr;                 // (the program's own goes before a DLL's)
    }
    for (const ImportedName& i : module.imports) {
        Symbol& s = symbols_[key(i.name)];
        if (s.place || s.import != nullptr) continue;
        s.name = i.name;
        s.import = &i;
    }
}

// Ties the externals of a module to their symbols.
void Program::ask(std::size_t m) {
    const ObjectModule& module = modules_[m];
    externals_.resize(std::max(externals_.size(), m + 1));
    for (const ExternalName& e : module.externals) {
        if (e.is_local) {
            const auto own = std::ranges::find_if(module.publics, [&](const PublicName& p) { return p.is_local && p.name == e.name; });
            if (own == module.publics.end()) throw Fault(fault::kUndefined, std::format("{} is an undefined reference", e.name));
            local_.push_back(std::make_unique<Symbol>(Symbol{.name = e.name, .place = Symbol::Place{m, own->segment, own->offset}, .import = nullptr, .users = {m}}));
            externals_[m].push_back(local_.back().get());
            continue;
        }
        Symbol& s = symbols_[key(e.name)];
        if (s.name.empty()) s.name = e.name;
        if (s.users.empty() || s.users.back() != m) s.users.push_back(m);
        externals_[m].push_back(&s);
    }
}

// Takes modules out of the libraries as long as one has a name that is still missing.
void Program::resolve(const FindModule& find) {
    std::vector<std::string> wanted;
    if (!plan_.start.empty()) wanted.push_back(plan_.start);
    for (const PlannedExport& e : plan_.exports) wanted.push_back(e.internal);
    for (const std::string& name : wanted) {
        Symbol& s = symbols_[key(name)];
        if (s.name.empty()) s.name = name;
    }
    const auto is_missing = [](const Symbol& s) { return !s.place && s.import == nullptr; };
    const auto bring = [&](const std::string& name) {
        auto module = find(name);
        if (!module) return;
        modules_.push_back(std::move(*module));
        define(modules_.size() - 1);
        ask(modules_.size() - 1);
    };
    for (const std::string& name : wanted)
        if (is_missing(symbols_.at(key(name)))) bring(name);
    for (std::size_t m = 0; m < modules_.size(); ++m)
        for (std::size_t e = 0; e < externals_[m].size(); ++e)
            if (is_missing(*externals_[m][e])) bring(std::string(externals_[m][e]->name));
}

std::vector<const Symbol*> Program::undefined() const {
    std::vector<const Symbol*> out;
    for (const auto& [name, s] : symbols_)
        if (!s.place && s.import == nullptr) out.push_back(&s);
    return out;
}

// Gives the variables that several modules may define, and no one did, their places: a module of the linker's own.
void Program::make_commons() {
    struct Common {
        std::uint32_t size = 0;
        bool is_far = false;
    };
    std::vector<std::pair<Symbol*, Common>> all;
    for (std::size_t m = 0; m < modules_.size(); ++m)
        for (std::size_t e = 0; e < modules_[m].externals.size(); ++e) {
            const ExternalName& name = modules_[m].externals[e];
            Symbol* const s = externals_[m][e];
            if (!name.common_size || s->place) continue;
            auto at = std::ranges::find(all, s, &std::pair<Symbol*, Common>::first);
            if (at == all.end()) at = all.insert(all.end(), {s, {}});
            at->second.size = std::max(at->second.size, *name.common_size);
            at->second.is_far |= name.is_far_common;
        }
    if (all.empty()) return;
    ObjectModule own;
    own.name = own.file = "";
    ObjectSegment near_data{.name = "c_common", .class_name = "BSS", .alignment = 4};
    for (auto& [symbol, common] : all) {
        if (common.is_far) {
            own.segments.push_back({.name = "FAR_BSS", .class_name = "FAR_BSS", .alignment = 16, .joining = ObjectSegment::Joining::Private, .size = common.size});
            symbol->place = Symbol::Place{modules_.size(), own.segments.size() - 1, 0};
            continue;
        }
        near_data.size = up_to(near_data.size, near_data.alignment);
        symbol->place = Symbol::Place{modules_.size(), std::nullopt, near_data.size};
        near_data.size += common.size;
    }
    if (near_data.size != 0) {
        for (auto& [symbol, common] : all)
            if (!common.is_far) symbol->place->segment = own.segments.size();
        own.groups.push_back({std::string(kDataGroup), {own.segments.size()}});
        own.segments.push_back(std::move(near_data));
    }
    modules_.push_back(std::move(own));
    externals_.emplace_back();
}

// Puts the segments of one name, class and group together.
void Program::combine() {
    placed_.resize(modules_.size());
    for (std::size_t m = 0; m < modules_.size(); ++m) {
        const ObjectModule& module = modules_[m];
        for (std::size_t i = 0; i < module.segments.size(); ++i) {
            const ObjectSegment& s = module.segments[i];
            const auto group = std::ranges::find_if(module.groups, [&](const ObjectGroup& g) { return std::ranges::find(g.segments, i) != g.segments.end(); });
            const std::string in = group == module.groups.end() ? std::string() : group->name;
            auto at = s.joining == ObjectSegment::Joining::Private
                          ? segments_.end()
                          : std::ranges::find_if(segments_, [&](const CombinedSegment& c) { return c.name == s.name && c.class_name == s.class_name && c.is_32 == s.is_32 && (c.group == in || in.empty() || c.group.empty()); });
            if (at == segments_.end()) {
                segments_.push_back({.name = s.name, .class_name = s.class_name, .group = in, .is_code = is_code(s.class_name), .is_32 = s.is_32});
                at = segments_.end() - 1;
            }
            if (at->group.empty()) at->group = in;
            const bool is_common = s.joining == ObjectSegment::Joining::Common;
            const std::uint32_t offset = is_common ? 0 : up_to(at->size, s.alignment);
            placed_[m].emplace_back(at - segments_.begin(), at->parts.size());
            at->parts.push_back({m, i, offset});
            at->alignment = std::max(at->alignment, s.alignment);
            at->size = std::max(at->size, offset + s.size);
            if (!s.bytes.empty()) at->stored = std::max(at->stored, offset + static_cast<std::uint32_t>(s.bytes.size()));
        }
    }
}

// The order that was asked for. For the rest, classes stand in the order in which the modules have them.
void Program::put_in_order() {
    const auto dos_order = [&](const CombinedSegment& s) {
        if (!plan_.has_dos_order) return 0;
        const std::string class_name = upper(s.class_name);
        if (s.group != kDataGroup) return s.is_code ? 0 : 1;
        return class_name == "BEGDATA" ? 2 : class_name == "BSS" ? 4 : class_name == "STACK" ? 5 : 3;
    };
    struct Rank {
        std::size_t class_at = 0, segment_at = 0;
        int dos = 0;
        auto operator<=>(const Rank&) const = default;
    };
    std::map<std::string, std::size_t> first_of_class;                  // (segments of one class stand together, where the class was first seen)
    for (std::size_t i = 0; i < segments_.size(); ++i) first_of_class.try_emplace(segments_[i].class_name, i);
    std::vector<std::pair<Rank, std::size_t>> ranks;
    for (std::size_t i = 0; i < segments_.size(); ++i) {
        const CombinedSegment& s = segments_[i];
        Rank r{plan_.order.size(), 0, dos_order(s)};
        if (const auto c = std::ranges::find(plan_.order, s.class_name, &ClassOrder::name); c != plan_.order.end()) {
            r.class_at = static_cast<std::size_t>(c - plan_.order.begin());
            r.segment_at = static_cast<std::size_t>(std::ranges::find(c->segments, s.name) - c->segments.begin());
            r.dos = 0;
        }
        ranks.emplace_back(r, i);
    }
    std::ranges::stable_sort(ranks, [&](const auto& a, const auto& b) {
        if (a.first != b.first) return a.first < b.first;
        return first_of_class.at(segments_[a.second].class_name) < first_of_class.at(segments_[b.second].class_name);
    });
    // (what a group has stands where the first of it does)
    std::vector<std::size_t> order;
    for (const auto& [rank, i] : ranks) {
        if (std::ranges::find(order, i) != order.end()) continue;
        order.push_back(i);
        if (segments_[i].group.empty()) continue;
        for (const auto& [other_rank, k] : ranks)
            if (segments_[k].group == segments_[i].group && std::ranges::find(order, k) == order.end()) order.push_back(k);
    }
    std::vector<CombinedSegment> sorted;
    std::vector<std::size_t> now(segments_.size());
    for (const std::size_t i : order) {
        now[i] = sorted.size();
        sorted.push_back(std::move(segments_[i]));
    }
    segments_ = std::move(sorted);
    for (auto& module : placed_)
        for (auto& [segment, part] : module) segment = now[segment];

    for (auto c = plan_.order.rbegin(); c != plan_.order.rend(); ++c) {
        if (std::ranges::find(segments_, c->name, &CombinedSegment::class_name) == segments_.end()) warn_(kNoClass, std::format("class name {} not found", c->name));
        for (const std::string& s : c->segments)
            if (std::ranges::find(segments_, s, &CombinedSegment::name) == segments_.end()) warn_(kNoSegment, std::format("segment name {} not found", s));
    }
}

// Makes the segments of the loader: a group is one, and code that may be packed goes together as far as it fits.
void Program::load() {
    // (What the directives say of `type data` goes for the code and the reverse: x86link has it so, and who writes directives for it counts on it.)
    using By = SegmentRule::By;
    for (CombinedSegment& s : segments_)
        for (const By by : {By::Type, By::Class, By::Name})
            for (const SegmentRule& r : plan_.segment_rules) {
                const std::string_view mine = by == By::Name ? std::string_view(s.name) : by == By::Class ? std::string_view(s.class_name) : s.is_code ? "DATA" : "CODE";
                if (r.by == by && upper(r.name) == upper(mine)) s.traits.take(r.traits);
            }
    const auto is_stack = [](const CombinedSegment& s) { return upper(s.class_name) == "STACK"; };
    std::uint32_t own_stack = 0;
    for (const CombinedSegment& s : segments_)
        if (is_stack(s)) own_stack += s.size;
    has_stack_ = plan_.stack_size || own_stack != 0;
    constexpr std::uint32_t kLeastStack = 0x200, kUsualStack = 0x1000;
    if (plan_.format == Format::Windows) stack_size_ = plan_.stack_size.value_or(own_stack >= kLeastStack ? own_stack : kUsualStack);
    const bool is_windows_16 = plan_.format == Format::Windows || plan_.format == Format::WindowsLibrary;
    for (std::size_t i = 0; i < segments_.size(); ++i) {
        CombinedSegment& s = segments_[i];
        const CombinedSegment* const before = i == 0 ? nullptr : &segments_[i - 1];
        bool goes_along = false;
        if (before != nullptr && !loaded_.empty()) {
            const LoadedSegment& last = loaded_.back();
            const std::uint32_t limit = (s.is_code ? plan_.packed_code : plan_.packed_data).value_or(0xFFFF);
            const std::uint32_t together = up_to(last.size, s.alignment) + s.size;
            goes_along = !s.group.empty() ? s.group == before->group : before->group.empty() && s.is_code == last.is_code && (last.size == 0 || together <= limit);
        }
        if (!goes_along) loaded_.push_back({.combined = {}, .is_code = s.is_code, .is_32 = s.is_32, .traits = s.traits});
        LoadedSegment& l = loaded_.back();
        s.loaded = loaded_.size() - 1;
        s.offset = up_to(l.size, s.alignment);
        if (s.stored != 0) l.stored = s.offset + s.stored;
        if (is_stack(s) && is_windows_16) s.size = stack_size_;
        l.size = s.offset + s.size;
        l.is_code &= s.is_code;             // (a group of both is data)
        l.combined.push_back(i);
    }
    // (the loader of Windows makes room for the stack behind the data group)
    for (LoadedSegment& l : loaded_)
        if (const CombinedSegment& last = segments_[l.combined.back()]; is_windows_16 && is_stack(last)) l.size = last.offset;
}

Location Program::location(std::size_t module, std::size_t segment, std::uint32_t offset) const {
    const auto [combined, part] = placed_[module][segment];
    const CombinedSegment& s = segments_[combined];
    return {s.loaded, s.offset + s.parts[part].offset + offset};
}

std::optional<Location> Program::location(const Symbol& symbol) const {
    if (!symbol.place || !symbol.place->segment) return std::nullopt;
    return location(symbol.place->module, *symbol.place->segment, symbol.place->offset);
}

std::optional<std::size_t> Program::group(const std::string& name) const {
    const auto s = std::ranges::find(segments_, name, &CombinedSegment::group);
    return s == segments_.end() ? std::nullopt : std::optional(s->loaded);
}

}  // namespace cb::build::linking
