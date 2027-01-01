// The parts of Program for objects of Microsoft's compilers for 32 bits, whose sections become those of the program, as LINK 2.50 does it.
#include <algorithm>
#include <format>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "build/link/fault.hpp"
#include "build/link/output.hpp"
#include "build/link/program.hpp"
#include "build/link/quick_sort.hpp"

namespace cb::build::linking {
namespace {

using namespace section_flags;
constexpr std::uint32_t kAccess = kExecutable | kReadable | kWritable;

// .text$b is a part of .text
std::string whole_name(const std::string& name) { return name.substr(0, name.find('$', 1)); }

// What a segment of an OMF object is called among sections, and what it is.
std::string section_name(const ObjectSegment& s) {
    if (s.section_flags != 0) return s.name;
    if (s.class_name == "CODE") return ".text";
    if (s.class_name == "BSS") return ".bss";
    return s.class_name == "CONST" ? ".rdata" : s.class_name == "DATA" ? ".data" : s.name;
}
std::uint32_t flags_of(const ObjectSegment& s) {
    if (s.section_flags != 0) return s.section_flags;
    const std::string name = section_name(s);
    return name == ".text" ? kCode | kExecutable | kReadable : name == ".bss" ? kNoData | kReadable | kWritable : name == ".rdata" ? kData | kReadable : kData | kReadable | kWritable;
}

bool is_import_table(const std::string& section) { return section == ".idata$4" || section == ".idata$5"; }

}  // namespace

// The directives name an export as the source has it; what is not there under any name is said here.
void Program::name_exports() {
    std::vector<PlannedExport> found;
    for (PlannedExport& e : plan_.exports) {
        if (find_export(e)) found.push_back(std::move(e));
        else say_(fault::kNoExport, std::format("the export {} is nowhere", e.internal));
    }
    plan_.exports = std::move(found);
}
// The module has it as it is, as _name, _name@4, @name@4 or ?name@@... And DLL.NAME is a function of another DLL.
bool Program::find_export(PlannedExport& e) const {
    const auto has = [&](const std::string& name) {
        const auto at = symbols_.find(key(name));
        return at != symbols_.end() && at->second.place;
    };
    if (has(e.internal)) return true;
    if (!e.internal.starts_with('?') && e.internal.find('.') != std::string::npos) {
        e.passed_on = e.internal;
        return true;
    }
    if (has("_" + e.internal)) {
        e.internal.insert(0, 1, '_');
        return true;
    }
    for (const std::string& begin : {"_" + e.internal + "@", "@" + e.internal + "@", "?" + e.internal + "@"}) {
        const auto at = std::ranges::find_if(symbols_, [&](const auto& s) { return s.second.place && s.second.name.starts_with(begin); });
        if (at == symbols_.end()) continue;
        e.internal = at->second.name;
        return true;
    }
    return false;
}

// Goes through the names in the order in which they were asked for; what a module that is taken asks for comes behind them, and is looked for in
// the same library when it is its turn.
void Program::resolve_in_turn(Libraries& libraries) {
    const auto is_open = [](const Symbol& s) { return s.is_missing() && !s.may_be_common && !(s.has_stand_in && !s.is_wanted) && !(s.users.empty() && !s.is_wanted); };
    for (bool has_taken = true; has_taken;) {
        has_taken = false;
        for (std::size_t l = 0; l < libraries.all().size(); ++l) {
            // (LINK opens a library that only an object asks for when a name is missing, but the first of all always)
            if (l == 0 || (plan_.has_code_view && l >= libraries_searched_ && std::ranges::any_of(asked_in_turn_, [&](const Symbol* s) { return is_open(*s); }))) libraries_searched_ = std::max(libraries_searched_, l + 1);
            for (std::size_t i = 0; i < asked_in_turn_.size(); ++i) {
                const Symbol& s = *asked_in_turn_[i];
                if (!is_open(s)) continue;
                const auto at = libraries.all()[l].find(s.name);
                if (!at || !taken_.emplace(l, *at).second) continue;
                bring(libraries.all()[l].module(*at), l, libraries);
                has_taken = true;
            }
        }
    }
}

// What stands apart is there only when something that is there refers to it, or a name that is wanted.
void Program::leave_out_unreached() {
    using At = std::pair<std::size_t, std::size_t>;
    std::set<At> reached;
    std::vector<At> next;
    const auto reach = [&](std::size_t m, std::size_t segment) {
        if (!left_out_.contains({m, segment}) && reached.emplace(m, segment).second) next.emplace_back(m, segment);
    };
    const auto reach_symbol = [&](Symbol& s) {
        if (!s.place) return;
        s.is_reached = true;
        if (s.place->segment) reach(s.place->module, *s.place->segment);
    };
    for (std::size_t m = 0; m < modules_.size(); ++m)
        for (std::size_t i = 0; i < modules_[m].segments.size(); ++i)
            if (!modules_[m].segments[i].apart) reach(m, i);
    for (auto& [key, s] : symbols_)
        if (s.is_wanted) reach_symbol(s);
    while (!next.empty()) {
        const auto [m, i] = next.back();
        next.pop_back();
        for (const Fixup& f : modules_[m].segments[i].fixups) {
            if (f.target.kind == Reference::Kind::Segment) reach(m, f.target.index);
            else if (f.target.kind == Reference::Kind::External) reach_symbol(*externals_[m][f.target.index]);
        }
        for (std::size_t k = 0; k < modules_[m].segments.size(); ++k)
            if (const auto& apart = modules_[m].segments[k].apart; apart && apart->choice == Apart::Choice::With && apart->with == i) reach(m, k);
    }
    for (std::size_t m = 0; m < modules_.size(); ++m)
        for (std::size_t i = 0; i < modules_[m].segments.size(); ++i)
            if (!reached.contains({m, i})) left_out_.emplace(m, i);
}

// The variables that several modules may define and none did: behind the rest of .bss, those of the objects first and then those of each library, the
// last first. (LINK 2.50 puts each before the others of its list.)
void Program::make_common_section() {
    struct Common {
        Symbol* symbol = nullptr;
        std::uint32_t size = 0;
        std::size_t source = 0;
    };
    std::vector<Common> all;
    source_.resize(modules_.size(), 0);
    for (std::size_t m = 0; m < modules_.size(); ++m)
        for (std::size_t e = 0; e < modules_[m].externals.size(); ++e) {
            const auto& size = modules_[m].externals[e].common_size;
            Symbol* const s = externals_[m][e];
            if (!size || s->place) continue;
            const auto at = std::ranges::find(all, s, &Common::symbol);
            if (at == all.end()) all.push_back({s, *size, source_[m]});
            else at->size = std::max(at->size, *size);
        }
    if (all.empty()) return;
    commons_ = modules_.size();
    // (where they stand is known only when those that nothing refers to are out)
    for (const Common& c : all) c.symbol->place = Symbol::Place{*commons_, std::nullopt, 0};
    modules_.emplace_back();
    externals_.emplace_back();
    if (plan_.leaves_out_functions) leave_out_unreached();
    std::vector<ObjectSegment>& own = modules_.back().segments;
    std::ranges::reverse(all);
    std::ranges::stable_sort(all, {}, &Common::source);
    for (const Common& c : all) {
        if (plan_.leaves_out_functions && !c.symbol->is_reached) {
            continue;
        }
        std::uint32_t alignment = 1;
        while (alignment < 16 && alignment < c.size) alignment *= 2;
        c.symbol->place->segment = own.size();
        own.push_back({.name = ".bss", .class_name = "BSS", .alignment = alignment, .is_32 = true, .section_flags = kNoData | kReadable | kWritable, .size = c.size});
    }
}

// Which sections go into another: what the directives say goes before what the objects say.
std::string Program::merged_into(const std::string& section) const {
    std::string at = section;
    const std::size_t most = plan_.merged_sections.size() + modules_.size();
    for (std::size_t steps = 0; steps <= most; ++steps) {               // (they may lead round in a circle)
        const auto next = [&]() -> const std::string* {
            for (const auto& [from, to] : plan_.merged_sections)
                if (from == at) return &to;
            for (const ObjectModule& m : modules_)
                for (const auto& [from, to] : m.merged_sections)
                    if (from == at) return &to;
            return nullptr;
        }();
        if (next == nullptr || *next == at) break;
        at = *next;
    }
    return at;
}

// LINK 2.50 has it in front of the constants, with room for the program's name, the frames (that may be none) and the CodeView information.
void Program::make_debug_directory() {
    debug_directory_ = modules_.size();
    modules_.emplace_back();
    externals_.emplace_back();
    constexpr std::uint32_t kEntries = 3, size = kDebugEntrySize * kEntries;
    modules_.back().segments.push_back({.name = ".rdata", .class_name = "DATA", .alignment = 4, .is_32 = true, .section_flags = kData | kReadable, .size = size, .bytes = Bytes(size)});
}

// With directives, too, the parts of a section of COFF objects stand together where the first of them does, in the order of their names: the C library
// calls what is between .CRT$XCA and .CRT$XCZ.
void Program::gather_sections(std::vector<Ranked>& segments) const {
    const auto is_section = [&](std::size_t i) {
        const CombinedSegment::Part& first = segments_[i].parts.front();
        return modules_[first.module].segments[first.segment].section_flags != 0;
    };
    using Section = std::tuple<Rank, std::string, std::string>;
    std::vector<std::pair<Section, std::vector<Ranked>>> sections;
    for (const Ranked& s : segments) {
        const CombinedSegment& segment = segments_[s.second];
        const bool may_gather = is_section(s.second);
        const Section mine{s.first, segment.class_name, whole_name(segment.name)};
        auto at = !may_gather ? sections.end() : std::ranges::find_if(sections, [&](const auto& known) { return known.first == mine && is_section(known.second.front().second); });
        if (at == sections.end()) at = sections.insert(at, {mine, {}});
        at->second.push_back(s);
    }
    segments.clear();
    for (auto& [section, parts] : sections) {
        std::ranges::stable_sort(parts, {}, [&](const Ranked& s) { return segments_[s.second].name; });
        segments.insert(segments.end(), parts.begin(), parts.end());
    }
}

void Program::make_sections() {
    struct Section {
        std::string name;
        std::vector<std::string> sources;                               // the names of sections that are in it, without what follows $
        std::uint32_t flags = 0;
        std::vector<std::size_t> combined;
    };
    std::vector<Section> all;
    std::set<std::string> names;
    if (commons_) names.insert(merged_into(".bss"));
    placed_.resize(modules_.size());
    std::vector<std::size_t> order;
    if (debug_directory_) order.push_back(*debug_directory_);
    for (std::size_t m = 0; m < modules_.size(); ++m)
        if (m != debug_directory_) order.push_back(m);
    for (const std::size_t m : order) {
        placed_[m].resize(modules_[m].segments.size());
        for (std::size_t i = 0; i < modules_[m].segments.size(); ++i) {
            const ObjectSegment& s = modules_[m].segments[i];
            const std::string full = section_name(s);
            if (s.size != 0) names.insert(merged_into(whole_name(full)));
            if ((left_out_.contains({m, i}) && !is_import_table(full)) || s.size == 0) continue;
            const std::string source = whole_name(full), name = merged_into(source);
            auto at = std::ranges::find(all, name, &Section::name);
            if (at == all.end()) at = all.insert(all.end(), {.name = name, .sources = {name}});
            if (source == name && at->flags == 0) at->flags = flags_of(s);
            if (std::ranges::find(at->sources, source) == at->sources.end()) at->sources.push_back(source);
            auto c = std::ranges::find_if(at->combined, [&](std::size_t k) { return segments_[k].name == full; });
            if (c == at->combined.end()) {
                at->combined.push_back(segments_.size());
                c = at->combined.end() - 1;
                const std::uint32_t flags = flags_of(s);
                segments_.push_back({.name = full, .class_name = (flags & kCode) != 0 ? "CODE" : (flags & kNoData) != 0 ? "BSS" : "DATA", .group = name, .is_code = (flags & kCode) != 0, .is_32 = true});
            }
            placed_[m][i] = Placed{*c, segments_[*c].parts.size()};
            segments_[*c].parts.push_back({m, i, 0});
        }
    }
    sections_left_out_ = names.size() - all.size();
    for (Section& s : all) {
        // (in a driver the code of an object comes first)
        std::ranges::stable_sort(s.combined, {}, [&](std::size_t k) { return std::tuple(is_driver() && !segments_[k].is_code, std::ranges::find(s.sources, whole_name(segments_[k].name)) - s.sources.begin(), segments_[k].name); });
        if (s.flags == 0) s.flags = flags_of(modules_[segments_[s.combined.front()].parts.front().module].segments[segments_[s.combined.front()].parts.front().segment]);
        for (const auto& [name, flags] : plan_.section_flags)
            if (name == s.name) s.flags = flags | (s.flags & (kCode | kData | kNoData | ((flags & kAccess) == 0 ? kAccess : 0)));
    }
    std::ranges::stable_sort(all, {}, [](const Section& s) {
        constexpr std::string_view kOrder[] = {".bss", ".rdata", ".data", ".idata"};
        return (s.flags & kCode) != 0 ? 0 : 1 + (std::ranges::find(kOrder, s.name) - std::begin(kOrder));
    });

    // (the directives name the segments of the objects, and what is thrown away stands behind the rest)
    const auto traits_of = [&](const Section& s) {
        SegmentTraits traits;
        if ((s.flags & kDiscardable) != 0) traits.is_discardable = true;
        if ((s.flags & kShared) != 0) traits.is_shared = true;
        if ((s.flags & kWritable) == 0 && (s.flags & kCode) == 0) traits.is_read_only = true;
        for (const SegmentRule& r : plan_.segment_rules)
            if (r.by == SegmentRule::By::Name && std::ranges::find(s.sources, r.name) != s.sources.end()) traits.take(r.traits);
        return traits;
    };
    if (is_driver()) std::ranges::stable_partition(all, [&](const Section& s) { return !traits_of(s).is_discardable.value_or(false); });

    for (CombinedSegment& c : segments_)
        if (is_import_table(c.name)) sort_imports(c);

    check_first_functions();

    std::vector<CombinedSegment> sorted;
    std::vector<std::size_t> now(segments_.size());
    std::uint32_t next = first_address_ = plan_.section_alignment;
    for (const Section& s : all) {
        LoadedSegment l{.name = s.name, .address = next, .section_flags = s.flags, .is_code = (s.flags & kCode) != 0, .is_32 = true};
        for (const std::size_t k : s.combined) {
            now[k] = sorted.size();
            l.combined.push_back(sorted.size());
            CombinedSegment c = std::move(segments_[k]);
            c.loaded = loaded_.size();
            place_parts(c, l.size);
            l.size = c.offset + c.size;
            if (c.stored != 0) l.stored = c.offset + c.stored;
            sorted.push_back(std::move(c));
        }
        if (is_driver()) l.traits = traits_of(s);
        next = up_to(next + l.size, plan_.section_alignment);
        loaded_.push_back(std::move(l));
    }
    segments_ = std::move(sorted);
    for (auto& module : placed_)
        for (auto& placed : module)
            if (placed) placed->segment = now[placed->segment];
    find_asked_sections();
    if (plan_.format == Format::Nt || plan_.format == Format::NtLibrary) stack_size_ = plan_.stack_size.value_or(0x100000);
}

void Program::check_first_functions() const {
    constexpr int kNotThere = 1119, kNotApart = 1120;
    for (const std::string& name : plan_.first_functions) {
        const Symbol* const s = symbol(name);
        if (s == nullptr || !s->place) say_(kNotThere, std::format("the order names {}, which is nowhere", name));
        else if (!s->place->segment || !modules_[s->place->module].segments[*s->place->segment].apart) say_(kNotApart, std::format("the order names {}, which has no section to itself", name));
    }
}

// The tables of the functions of each DLL: together, and the module that ends the table behind the others.
void Program::sort_imports(CombinedSegment& c) {
    const auto dll = [&](const CombinedSegment::Part& p) -> const std::string& { return modules_[p.module].name; };
    quick_sort(c.parts, [&](const CombinedSegment::Part& a, const CombinedSegment::Part& b) { return dll(a).compare(dll(b)); });
    // (LINK 2.50 sorts before it leaves out)
    std::erase_if(c.parts, [&](const CombinedSegment::Part& p) {
        if (!left_out_.contains({p.module, p.segment})) return false;
        placed_[p.module][p.segment].reset();
        return true;
    });
    const auto is_end = [&](const CombinedSegment::Part& p) {
        return std::ranges::any_of(modules_[p.module].publics, [](const PublicName& name) { return name.name.starts_with('\x7F'); });
    };
    for (auto from = c.parts.begin(); from != c.parts.end();) {
        const auto to = std::find_if(from, c.parts.end(), [&](const CombinedSegment::Part& p) { return dll(p) != dll(*from); });
        std::stable_partition(from, to, [&](const CombinedSegment::Part& p) { return !is_end(p); });
        from = to;
    }
    for (std::size_t i = 0; i < c.parts.size(); ++i) placed_[c.parts[i].module][c.parts[i].segment]->part = i;
}

// (the module that describes a DLL knows only the names of the sections with its tables)
void Program::find_asked_sections() {
    for (const auto& [module, symbol] : asked_sections_) {
        const auto s = std::ranges::find(segments_, symbol->name, &CombinedSegment::name);
        if (s == segments_.end()) continue;
        const auto part = std::ranges::find_if(s->parts, [&](const CombinedSegment::Part& p) { return modules_[p.module].name == modules_[module].name; });
        if (part != s->parts.end()) symbol->place = Symbol::Place{part->module, part->segment, 0};
    }
}

// Behind what the loaded segment has already. The functions that are to be the first (/ORDER) stand in front.
void Program::place_parts(CombinedSegment& c, std::uint32_t begin) {
    std::vector<std::size_t> order(c.parts.size());
    for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
    if (!plan_.first_functions.empty())
        std::ranges::stable_sort(order, {}, [&](std::size_t i) {
            const auto& apart = modules_[c.parts[i].module].segments[c.parts[i].segment].apart;
            return apart ? std::ranges::find(plan_.first_functions, apart->name) - plan_.first_functions.begin() : static_cast<std::ptrdiff_t>(plan_.first_functions.size());
        });
    bool is_first = true;
    std::uint32_t end = begin;
    for (const std::size_t i : order) {
        CombinedSegment::Part& part = c.parts[i];
        const ObjectSegment& s = modules_[part.module].segments[part.segment];
        const std::uint32_t at = up_to(end, s.alignment);
        if (std::exchange(is_first, false)) c.offset = at;
        part.offset = at - c.offset;
        c.alignment = std::max(c.alignment, s.alignment);
        end = at + s.size;
        if (!s.bytes.empty()) c.stored = part.offset + static_cast<std::uint32_t>(s.bytes.size());
    }
    c.size = end - c.offset;
}

}  // namespace cb::build::linking
