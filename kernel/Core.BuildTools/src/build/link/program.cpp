#include "build/link/program.hpp"

#include <algorithm>
#include <cctype>
#include <format>
#include <iterator>
#include <utility>

#include "build/link/fault.hpp"
#include "build/link/output.hpp"
#include "build/link/import_module.hpp"
#include "build/link/table_of_link.hpp"

namespace cb::build::linking {
namespace {

constexpr int kRedefined = 1027, kNoClass = 1047, kNoSegment = 1046;    // warnings
constexpr std::string_view kDataGroup = "DGROUP";

std::string upper(std::string_view s) {
    std::string out(s);
    std::ranges::transform(out, out.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return out;
}

bool is_code(std::string_view class_name) { return upper(class_name).ends_with("CODE"); }

}  // namespace

Program::Program(Plan plan, std::vector<ObjectModule> modules, Libraries& libraries, Say say) : plan_(std::move(plan)), say_(std::move(say)), modules_(std::move(modules)) {
    for (const ImportedName& i : plan_.imports) {
        Symbol& s = symbols_[key(i.name)];
        s.name = i.name;
        s.import = &i;
    }
    for (const Alias& a : plan_.aliases) define(a);
    if (plan_.is_like_link_32) {
        link_sections(libraries);
        return;
    }
    std::vector<std::string> wanted = plan_.wanted;
    if (!plan_.start.empty()) wanted.push_back(plan_.start);
    for (const PlannedExport& e : plan_.exports) wanted.push_back(e.internal);
    for (const std::string& name : wanted) {
        asked(name).is_wanted = true;
    }
    for (const std::string& name : plan_.libraries)
        if (!libraries.add(name)) cannot_open(name, libraries);
    for (std::size_t m = 0; m < modules_.size(); ++m) define(m);
    for (std::size_t m = 0; m < modules_.size(); ++m) ask(m);
    for (std::size_t m = 0; m < modules_.size(); ++m) take_libraries_of(m, libraries);
    for (const std::string& name : plan_.system_libraries) libraries.add(name);
    resolve(libraries);
    say_what_is_not_there();
    take_stand_ins();
    if (plan_.leaves_out_functions) leave_out_unused();
    make_commons();
    if (is_flat()) {
        make_imports();
        make_own_addresses();
    }
    combine();
    put_in_order();
    load();
    name_ends_of_data();
}

// Where the variables without a first value begin and end: names that the linker gives, unless a module has them. A C library's startup asks for them.
void Program::name_ends_of_data() {
    const auto is_of = [&](std::string_view name) { return [name](const CombinedSegment& s) { return upper(s.class_name) == name && !s.parts.empty(); }; };
    const auto first = std::ranges::find_if(segments_, is_of("BSS"));
    if (first == segments_.end()) return;
    const auto name = [&](std::string_view what, const Symbol::Place& place) {
        for (const std::string prefix : {"_", "__"}) {
            const std::string full = prefix + std::string(what);
            auto s = symbols_.find(key(full));
            // (LINK has them when it puts the segments in order, asked for or not)
            if (s == symbols_.end() && plan_.is_like_link && has_dos_order()) s = symbols_.emplace(key(full), Symbol{.name = full}).first;
            if (s != symbols_.end() && s->second.is_missing()) s->second.place = place;
        }
    };
    const auto begin_of = [](const CombinedSegment& s) { return Symbol::Place{s.parts.front().module, s.parts.front().segment, 0}; };
    name("edata", begin_of(*first));
    // (for LINK the variables end where the stack behind them begins)
    const auto stack = std::ranges::find_if(segments_, is_of("STACK"));
    if (plan_.is_like_link && stack != segments_.end() && stack->group == first->group) return name("end", begin_of(*stack));
    const auto last = std::ranges::find_if(segments_.rbegin(), segments_.rend(), is_of("BSS"));
    if (plan_.is_like_link && !is_for_dos() && !last->group.empty()) {  // (it counts from the beginning of the group)
        const auto group = std::ranges::find_if(segments_, [&](const CombinedSegment& s) { return s.group == last->group && !s.parts.empty(); });
        return name("end", {group->parts.front().module, group->parts.front().segment, last->offset + last->size - group->offset});
    }
    const CombinedSegment::Part& part = last->parts.back();
    name("end", {part.module, part.segment, last->size - part.offset});
}

// The same for objects with sections, in the order of LINK 2.50.
void Program::link_sections(Libraries& libraries) {
    for (std::size_t m = 0; m < modules_.size(); ++m) define(m);
    for (std::size_t m = 0; m < modules_.size(); ++m) ask(m);
    name_exports();
    for (std::size_t m = 0; m < modules_.size(); ++m) take_wishes_of(m);
    const auto want = [&](const std::string& name) { asked(name).is_wanted = true; };
    if (!plan_.start.empty()) want(plan_.start);
    for (const std::string& name : plan_.wanted) want(name);
    for (const PlannedExport& e : plan_.exports)
        if (e.passed_on.empty()) want(e.internal);
    for (const std::string& name : plan_.libraries)
        if (!libraries.add(name)) throw Fault(fault::kNoLibrary, std::format("cannot open {} : no such file", library_file_name(name)));
    libraries_searched_ = libraries.all().size();
    for (std::size_t m = 0; m < modules_.size(); ++m) take_libraries_of(m, libraries);
    resolve_in_turn(libraries);
    take_stand_ins();
    doubles_ = left_out_;
    make_own_addresses();
    make_common_section();
    if (plan_.leaves_out_functions && !commons_) leave_out_unreached();
    if (plan_.has_code_view) make_debug_directory();
    make_sections();
}

std::string Program::key(const std::string& name) const { return plan_.is_case_exact ? name : upper(name); }

const Symbol* Program::symbol(const std::string& name) const {
    std::string mine = key(name);
    // (who asked before the alias was known has left the symbol there, without a place)
    const auto is_there = [&] {
        const auto at = symbols_.find(mine);
        return at != symbols_.end() && !at->second.is_missing();
    };
    for (std::size_t steps = 0; steps <= aliases_.size() && !is_there(); ++steps) {     // (they may lead round in a circle)
        const auto other = aliases_.find(mine);
        if (other == aliases_.end()) break;
        mine = key(other->second);
    }
    const auto at = symbols_.find(mine);
    return at == symbols_.end() ? nullptr : &at->second;
}

void Program::define(std::size_t m) {
    const ObjectModule& module = modules_[m];
    for (const PublicName& p : module.publics) {
        if (p.is_local) continue;
        Symbol& s = symbols_[key(p.name)];
        if (s.place) {
            const auto apart = [&](const Symbol::Place& at) { return at.segment && modules_[at.module].segments[*at.segment].apart; };
            const auto& mine = p.segment ? module.segments[*p.segment].apart : std::optional<Apart>();
            // (the jump to a DLL's function: the program has one of that name of its own)
            const bool is_jump = plan_.is_like_link_32 && mine && std::ranges::any_of(module.publics, [&](const PublicName& n) { return n.name == "__imp_" + p.name; });
            const bool are_two_only = plan_.is_like_link_32 && !is_jump && mine && mine->choice == Apart::Choice::Only;
            const bool is_larger = mine && mine->choice == Apart::Choice::Largest && apart(*s.place) && modules_[s.place->module].segments[*s.place->segment].size < module.segments[*p.segment].size;
            if (mine && (mine->choice != Apart::Choice::Only || is_jump) && !is_larger) {
                left_out_.emplace(m, *p.segment);               // (the first one is kept)
            } else if (apart(*s.place) && s.place->module != m && !are_two_only) {
                left_out_.emplace(s.place->module, *s.place->segment);      // (one that stands with others goes before)
                s.place = Symbol::Place{m, p.segment, p.offset, p.paragraph};
            } else {
                say_(plan_.allows_two_definitions ? kRedefined : fault::kRedefined, std::format("file {}: redefinition of {}{} ignored", module.called(), p.name, plan_.names_first_definition ? " by " + modules_[s.place->module].called() : ""));
            }
            continue;
        }
        s.name = p.name;
        s.place = Symbol::Place{m, p.segment, p.offset, p.paragraph};
        s.import = nullptr;                 // (the program's own goes before a DLL's)
    }
    for (const Alias& a : module.aliases) define(a);
    for (const ImportedName& i : module.imports) {
        Symbol& s = symbols_[key(i.name)];
        if (s.place || s.import != nullptr) continue;
        s.name = i.name;
        s.import = &i;
    }
}

// From now on who asks for the alias, or has done so, gets the other name. A name that is defined stays what it is.
void Program::define(const Alias& alias) {
    const std::string mine = key(alias.name);
    if (const auto at = symbols_.find(mine); at != symbols_.end() && !at->second.is_missing()) return;
    if (mine == key(alias.target) || !aliases_.try_emplace(mine, alias.target).second) return;
    const auto at = symbols_.find(mine);
    if (at == symbols_.end()) return;
    Symbol& from = at->second;
    Symbol& to = asked(alias.target);
    for (const std::size_t m : from.users)
        if (std::ranges::find(to.users, m) == to.users.end()) to.users.push_back(m);
    from.users.clear();
    to.is_wanted |= std::exchange(from.is_wanted, false);
    for (auto& module : externals_) std::ranges::replace(module, &from, &to);
}
// The symbol that somebody gets who asks for the name.
Symbol& Program::asked(const std::string& name) {
    std::string mine = key(name), as = name;
    for (std::size_t steps = 0; steps <= aliases_.size(); ++steps) {        // (they may lead round in a circle)
        const auto other = aliases_.find(mine);
        if (other == aliases_.end()) break;
        as = other->second;
        mine = key(as);
    }
    Symbol& s = symbols_[mine];
    if (s.name.empty()) {
        s.name = as;
        asked_in_turn_.push_back(&s);
    }
    return s;
}

// Ties the externals of a module to their symbols.
void Program::ask(std::size_t m) {
    const ObjectModule& module = modules_[m];
    externals_.resize(std::max(externals_.size(), m + 1));
    const auto tie = [&](const PublicName& p) {
        local_.push_back(std::make_unique<Symbol>(Symbol{.name = p.name, .place = Symbol::Place{m, p.segment, p.offset, p.paragraph}, .import = nullptr, .users = {m}}));
        externals_[m].push_back(local_.back().get());
    };
    for (const ExternalName& e : module.externals) {
        if (e.is_section) {
            local_.push_back(std::make_unique<Symbol>(Symbol{.name = e.name, .place = std::nullopt, .import = nullptr, .users = {m}}));
            externals_[m].push_back(local_.back().get());
            asked_sections_.emplace_back(m, local_.back().get());
            continue;
        }
        if (e.is_local) {
            const auto own = std::ranges::find_if(module.publics, [&](const PublicName& p) { return p.is_local && p.name == e.name; });
            if (own == module.publics.end()) throw Fault(fault::kUndefined, std::format("{} is an undefined reference", e.name));
            tie(*own);
            continue;
        }
        // (a function of the module's own that stands apart: the module may name it as if it were anybody's)
        const auto own = std::ranges::find_if(module.publics, [&](const PublicName& p) { return p.is_local && p.name == e.name && p.segment && module.segments[*p.segment].apart; });
        if (own != module.publics.end()) {
            tie(*own);
            continue;
        }
        Symbol& s = asked(e.name);
        if (s.users.empty() || s.users.back() != m) s.users.push_back(m);
        s.may_be_common |= e.common_size.has_value();
        s.has_stand_in |= e.otherwise.has_value() && !e.is_in_libraries;
        externals_[m].push_back(&s);
    }
}

// What an object itself says of names: those that are to be there, and those that it gives to others.
void Program::take_wishes_of(std::size_t m) {
    for (const std::string& name : modules_[m].wanted) asked(name).is_wanted = true;
    if (plan_.start.empty() && !modules_[m].entry.empty()) {
        plan_.start = "_" + modules_[m].entry;
        asked(plan_.start).is_wanted = true;
    }
    if (!plan_.takes_object_exports) return;
    for (const ExportedName& e : modules_[m].exports) asked(e.internal).is_wanted = true;
}

// LINK ends there; the directives go on, and say it only when a name is looked for there.
void Program::cannot_open(const std::string& library, const Libraries& libraries) {
    const std::string file = library_file_name(library);
    if (plan_.is_like_link || plan_.is_like_link_32) throw Fault(fault::kNoLibrary, std::format("cannot open {} : no such file", file));
    if (std::ranges::find(plan_.optional_libraries, library) != plan_.optional_libraries.end()) return;
    if (std::ranges::any_of(libraries_not_there_, [&](const NotThere& other) { return upper(other.file) == upper(file); })) return;
    libraries_not_there_.push_back({file, libraries.all().size()});
}

bool Program::is_looked_for(const Symbol& s) const {
    return s.is_missing() && !s.may_be_common && (!s.has_stand_in || s.is_wanted) && (!s.users.empty() || s.is_wanted);
}

void Program::say_what_is_not_there() const {
    for (const NotThere& library : libraries_not_there_) {
        const bool is_asked = std::ranges::any_of(asked_in_turn_, [&](const Symbol* s) { return is_looked_for(*s) || (s->place && library_of(s->place->module) > library.before); });
        if (is_asked) say_(fault::kNoLibrary, std::format("cannot open {} : No such file or directory", library.file));
    }
}

void Program::take_libraries_of(std::size_t m, Libraries& libraries) {
    if (!plan_.uses_default_libraries) return;
    for (const std::string& name : modules_[m].libraries)
        if (std::ranges::find(plan_.libraries_left_out, plain_library_name(name)) == plan_.libraries_left_out.end() && !libraries.add(name) && !plan_.is_like_link) cannot_open(name, libraries);
}

void Program::bring(ObjectModule module, std::size_t library, Libraries& libraries) {
    modules_.push_back(std::move(module));
    const std::size_t m = modules_.size() - 1;
    source_.resize(modules_.size(), 0);
    source_.back() = library + 1;
    define(m);
    ask(m);
    if (plan_.is_like_link_32) take_wishes_of(m);
    take_libraries_of(m, libraries);
}

// The module of a library with the name. A library of a DLL's functions may know the function alone: with it comes the place that has its address.
std::optional<std::size_t> Program::module_with(const std::string& name, const Library& library) const {
    const auto at = library.find(name);
    if (at || !is_flat() || !name.starts_with(kAddressOfImport)) return at;
    const std::string function = name.substr(kAddressOfImport.size());
    const Symbol* const s = symbol(function);
    return s == nullptr || s->is_missing() ? library.find_import(function) : std::nullopt;
}

// Goes through the names in the order in which they were first asked for, those that come up meanwhile as well: each that is missing comes out of the
// first library that has it.
bool Program::take_by_name(Libraries& libraries) {
    bool has_taken = false;
    for (std::size_t i = 0; i < asked_in_turn_.size(); ++i) {
        const Symbol& s = *asked_in_turn_[i];
        if (!is_looked_for(s)) continue;
        for (std::size_t l = 0; l < libraries.all().size(); ++l) {
            const auto at = module_with(s.name, libraries.all()[l]);
            if (!at || !taken_.emplace(l, *at).second) continue;
            bring(libraries.all()[l].module(*at), l, libraries);
            has_taken = true;
            break;
        }
    }
    return has_taken;
}

// The same as LINK does it: at one time it takes what has a missing name and, by the library's extended dictionary, what those need; what is missing
// after that comes at the next time.
bool Program::take_wave(std::size_t library, Libraries& libraries) {
    std::map<std::size_t, bool> wave;                                   // the modules, and whether a name is missing that is there
    std::vector<std::size_t> open;
    for (const auto& [key, s] : symbols_) {
        if (!s.is_missing() || s.may_be_common || (s.has_stand_in && !s.is_wanted) || (s.users.empty() && !s.is_wanted)) continue;
        if (const auto at = libraries.all()[library].find(s.name); at && wave.emplace(*at, true).second) open.push_back(*at);
    }
    while (plan_.uses_extended_dictionaries && !open.empty()) {
        const std::size_t m = open.back();
        open.pop_back();
        for (const std::size_t other : libraries.all()[library].needs(m))
            if (wave.emplace(other, false).second) open.push_back(other);
    }
    bool has_taken = false;
    for (const auto& [number, has_missing] : wave) {
        if (!taken_.emplace(library, number).second) continue;
        ObjectModule module = libraries.all()[library].module(number);
        // (the program has a function of its own in place of the library's: LINK says then that it is there twice)
        const auto is_there = [&](const PublicName& p) {
            const Symbol* const s = symbol(p.name);
            return !p.is_local && s != nullptr && !s->is_missing();
        };
        if (!has_missing && std::ranges::any_of(module.publics, is_there)) {
            taken_.erase({library, number});
            continue;
        }
        bring(std::move(module), library, libraries);
        has_taken = true;
    }
    return has_taken;
}

// Takes modules out of the libraries as long as one has a name that is still missing. LINK goes library by library, each until it gives nothing more,
// and then all of them again.
void Program::resolve(Libraries& libraries) {
    if (!plan_.is_like_link) {
        while (take_by_name(libraries)) {}
        return;
    }
    for (bool has_taken = true; has_taken;) {
        has_taken = false;
        for (std::size_t i = 0; i < libraries.all().size(); ++i)
            while (take_wave(i, libraries)) has_taken = true;
    }
}

// Names that nothing defines, but for which a module said what is to be taken then.
void Program::take_stand_ins() {
    for (std::size_t m = 0; m < modules_.size(); ++m)
        for (std::size_t e = 0; e < externals_[m].size(); ++e) {
            const auto& other = modules_[m].externals[e].otherwise;
            Symbol* const s = externals_[m][e];
            if (!other || !s->is_missing()) continue;
            externals_[m][e] = externals_[m][*other];
            std::erase(s->users, m);
        }
}

// What stands apart and no module names as an external goes, whoever refers to it: LINK 5.60's rule.
void Program::leave_out_unused() {
    for (const auto& [key, s] : symbols_)
        if (s.place && s.place->segment && modules_[s.place->module].segments[*s.place->segment].apart && s.users.empty() && !s.is_wanted && !is_imported_from_itself(s)) left_out_.emplace(s.place->module, *s.place->segment);
    for (std::size_t m = 0; m < modules_.size(); ++m)
        for (const PublicName& p : modules_[m].publics) {
            if (!p.is_local || !p.segment || !modules_[m].segments[*p.segment].apart) continue;
            const bool is_named = std::ranges::any_of(externals_[m], [&](const Symbol* s) { return s->place && s->place->module == m && s->place->segment == p.segment; });
            if (!is_named) left_out_.emplace(m, *p.segment);
        }
}

std::vector<const Symbol*> Program::undefined() const {
    std::vector<const Symbol*> out;
    if (plan_.is_like_link_32) {
        std::ranges::copy_if(asked_in_turn_, std::back_inserter(out), [](const Symbol* s) { return s->is_missing() && (s->is_wanted || !s->users.empty()); });
        return out;
    }
    for (const auto& [name, s] : symbols_)
        if (s.is_missing() && (s.is_wanted || !s.users.empty())) out.push_back(&s);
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
    const bool is_like_link = plan_.is_like_link;
    if (is_like_link) std::ranges::stable_sort(all, {}, [](const auto& c) { return place_in_table_of_link(c.first->name); });
    // (x86link gives each its own four bytes, LINK what an even size needs)
    const auto next_place = [&](std::uint32_t used, std::uint32_t size) { return up_to(used, !is_like_link ? 4 : size % 2 == 0 ? 2 : 1); };
    constexpr std::uint32_t kMost = 0x10000;
    commons_ = modules_.size();
    const bool is_32 = std::ranges::any_of(modules_, [](const ObjectModule& m) { return std::ranges::any_of(m.segments, [](const ObjectSegment& s) { return s.is_32 && !s.is_for_debuggers; }); });
    ObjectModule own;
    ObjectSegment near_data{.name = "c_common", .class_name = "BSS", .alignment = is_like_link ? 16u : 4u, .is_32 = is_32};
    for (auto& [symbol, common] : all) {
        if (common.is_far) {
            const bool fits = is_like_link && !own.segments.empty() && next_place(own.segments.back().size, common.size) + common.size <= kMost;
            if (!fits) own.segments.push_back({.name = "FAR_BSS", .class_name = "FAR_BSS", .alignment = 16, .joining = ObjectSegment::Joining::Private, .is_32 = is_32});
            ObjectSegment& s = own.segments.back();
            const std::uint32_t at = next_place(s.size, common.size);
            symbol->place = Symbol::Place{*commons_, own.segments.size() - 1, at};
            s.size = at + common.size;
            continue;
        }
        near_data.size = next_place(near_data.size, common.size);
        symbol->place = Symbol::Place{*commons_, std::nullopt, near_data.size};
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

// Puts the segments of one name, class and group together; what stands apart comes behind the rest of its segment.
void Program::combine() {
    placed_.resize(modules_.size());
    for (std::size_t m = 0; m < modules_.size(); ++m) placed_[m].resize(modules_[m].segments.size());
    for (const bool is_apart : {false, true})
        for (std::size_t m = 0; m < modules_.size(); ++m)
            for (std::size_t i = 0; i < modules_[m].segments.size(); ++i)
                if (modules_[m].segments[i].apart.has_value() == is_apart && !modules_[m].segments[i].is_for_debuggers && !left_out_.contains({m, i})) combine(m, i);
}
void Program::combine(std::size_t m, std::size_t i) {
    const ObjectModule& module = modules_[m];
    const ObjectSegment& s = module.segments[i];
    const auto group = std::ranges::find_if(module.groups, [&](const ObjectGroup& g) { return std::ranges::find(g.segments, i) != g.segments.end(); });
    const std::string in = group == module.groups.end() ? std::string() : group->name;
    // (LINK has segments of its own for far functions and far data that stand apart, each filled before the next)
    std::string name = s.name;
    std::uint32_t alignment = s.alignment;
    constexpr std::uint32_t kMost = 0x10000, kParagraph = 16;
    if (s.apart && s.apart->room != Apart::Room::InSegment) {
        if (!s.is_32) alignment = std::max(alignment, kParagraph);
        constexpr std::string_view kName = "COMDAT_SEG";
        const auto is_ours = [&](const CombinedSegment& c) { return c.name.starts_with(kName); };
        const auto last = std::ranges::find_if(segments_.rbegin(), segments_.rend(), [&](const CombinedSegment& c) { return is_ours(c) && c.class_name == s.class_name && c.is_32 == s.is_32; });
        const bool fits = last != segments_.rend() && (s.is_32 || up_to(last->size, s.alignment) + s.size <= kMost);
        name = fits ? last->name : std::format("{}{}", kName, std::ranges::count_if(segments_, is_ours) + 1);
    }
    auto at = s.joining == ObjectSegment::Joining::Private
                  ? segments_.end()
                  : std::ranges::find_if(segments_, [&](const CombinedSegment& c) { return c.name == name && c.class_name == s.class_name && c.is_32 == s.is_32 && (c.group == in || in.empty() || c.group.empty()); });
    if (at == segments_.end()) {
        segments_.push_back({.name = name, .class_name = s.class_name, .group = in, .is_code = is_code(s.class_name), .is_32 = s.is_32});
        at = segments_.end() - 1;
    }
    if (at->group.empty()) at->group = in;
    const std::uint32_t offset = s.joining == ObjectSegment::Joining::Common ? 0 : up_to(at->next, s.alignment);
    placed_[m][i] = Placed{static_cast<std::size_t>(at - segments_.begin()), at->parts.size()};
    at->parts.push_back({m, i, offset});
    at->alignment = std::max(at->alignment, alignment);
    at->next = std::max(at->next, offset + s.size);
    if (s.size != 0 || plan_.is_like_link) at->size = std::max(at->size, offset + s.size);
    if (!s.bytes.empty()) at->stored = std::max(at->stored, offset + static_cast<std::uint32_t>(s.bytes.size()));
}

// The order that was asked for. For the rest, classes stand in the order in which the modules have them.
bool Program::has_dos_order() const { return plan_.has_dos_order || (plan_.is_like_link && !plan_.order.empty()) || std::ranges::any_of(modules_, &ObjectModule::wants_dos_order); }
void Program::put_in_order() {
    const bool has_dos_order = this->has_dos_order();
    const auto dos_order = [&](const CombinedSegment& s) {
        if (!has_dos_order) return 0;
        const std::string class_name = upper(s.class_name);
        if (s.is_code) return 0;                // (also in the group: a .com file has all in one)
        if (s.group != kDataGroup) return 1;
        return class_name == "BEGDATA" ? 2 : class_name == "BSS" ? 4 : class_name == "STACK" ? 5 : 3;
    };
    // (Open Watcom's C library has a segment that is to be the first of the code)
    const auto is_behind_first = [&](const CombinedSegment& s) { return has_dos_order && !plan_.is_like_link && upper(s.class_name) == "CODE" && upper(s.name) != "BEGTEXT"; };
    struct Rank {
        std::size_t class_at = 0, segment_at = 0;
        int dos = 0;
        std::size_t first_of_class = 0;
        bool is_behind_first = false;
        auto operator<=>(const Rank&) const = default;
    };
    std::map<std::string, std::size_t> first_of_class;                  // (segments of one class stand together, where the class was first seen)
    for (std::size_t i = 0; i < segments_.size(); ++i) first_of_class.try_emplace(segments_[i].class_name, i);
    std::vector<std::pair<Rank, std::size_t>> ranks;
    for (std::size_t i = 0; i < segments_.size(); ++i) {
        const CombinedSegment& s = segments_[i];
        Rank r{plan_.order.size(), 0, dos_order(s), first_of_class.at(s.class_name), is_behind_first(s)};
        if (const auto c = std::ranges::find(plan_.order, s.class_name, &ClassOrder::name); c != plan_.order.end()) {
            r.class_at = static_cast<std::size_t>(c - plan_.order.begin());
            r.segment_at = static_cast<std::size_t>(std::ranges::find(c->segments, s.name) - c->segments.begin());
            r.dos = 0;
        }
        ranks.emplace_back(r, i);
    }
    std::ranges::stable_sort(ranks, {}, &std::pair<Rank, std::size_t>::first);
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
        for (auto& placed : module)
            if (placed) placed->segment = now[placed->segment];

    for (auto c = plan_.order.rbegin(); c != plan_.order.rend(); ++c) {
        if (std::ranges::find(segments_, c->name, &CombinedSegment::class_name) == segments_.end()) say_(kNoClass, std::format("class name {} not found", c->name));
        for (const std::string& s : c->segments)
            if (std::ranges::find(segments_, s, &CombinedSegment::name) == segments_.end()) say_(kNoSegment, std::format("segment name {} not found", s));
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
    if (is_for_dos()) stack_size_ = plan_.stack_size.value_or(own_stack >= kLeastStack || plan_.is_like_link ? own_stack : kUsualStack);
    if (plan_.format == Format::Nt) stack_size_ = plan_.stack_size.value_or(0x100000);
    if (is_for_dos()) {
        if (const auto s = std::ranges::find_if(segments_, is_stack); s != segments_.end()) s->size = stack_size_;
        return load_for_dos();
    }
    const bool has_own_page = is_flat() && !plan_.is_like_link && has_dos_order();      // (what has no first value: x86link gives it one then)
    for (std::size_t i = 0; i < segments_.size(); ++i) {
        CombinedSegment& s = segments_[i];
        const CombinedSegment* const before = i == 0 ? nullptr : &segments_[i - 1];
        bool goes_along = false;
        if (before != nullptr && !loaded_.empty()) {
            const LoadedSegment& last = loaded_.back();
            const std::uint32_t limit = (s.is_code ? plan_.packed_code : plan_.packed_data).value_or(0xFFFF);
            const std::uint32_t together = up_to(last.size, s.alignment) + s.size;
            const bool may_pack = s.is_code || plan_.packed_data || !plan_.is_like_link;        // (LINK packs data only when it was told to)
            // (what Windows keeps in memory has one class, whatever its segments are called: an object for each class)
            if (is_driver()) goes_along = last.size == 0 || s.size == 0 || (before->group == s.group && (!s.group.empty() || before->class_name == s.class_name));
            else if (is_flat()) goes_along = before->group == s.group && s.is_code == last.is_code && s.traits == last.traits;
            else goes_along = !s.group.empty() ? s.group == before->group : before->group.empty() && s.is_code == last.is_code && may_pack && (last.size == 0 || together <= limit);
        }
        if (!goes_along) loaded_.push_back({.combined = {}, .is_code = s.is_code, .is_32 = s.is_32, .traits = s.traits});
        LoadedSegment& l = loaded_.back();
        if (l.size == 0) l.traits = s.traits;               // (those of the first that is not empty)
        if (l.size == 0 && is_driver()) l.is_code = s.is_code, l.is_32 = s.is_32;
        s.loaded = loaded_.size() - 1;
        const bool begins_without_data = has_own_page && l.size != 0 && s.group == kDataGroup && upper(s.class_name) == "BSS" && upper(before->class_name) != "BSS";
        s.offset = up_to(l.size, begins_without_data ? std::max(plan_.section_alignment, s.alignment) : s.alignment);
        if (s.stored != 0) l.stored = s.offset + s.stored;
        if (is_stack(s) && is_for_windows_16()) l.stack = s.size = stack_size_;
        if (s.size != 0 || !is_driver()) l.size = s.offset + s.size;        // (an empty one does not round up a driver's object)
        constexpr std::uint32_t kMost = 0x10000;
        if (!s.is_32 && is_for_windows_16() && l.size > kMost) say_(fault::kTooLarge, std::format("size of segment {} exceeds 64k by {} bytes", s.name, l.size - kMost));
        if (is_flat() && s.is_32 != l.is_32) say_(fault::kMixedSizes, std::format("cannot combine 32-bit segments ({}) with 16-bit segments ({})", s.is_32 ? s.name : segments_[l.combined.front()].name, s.is_32 ? segments_[l.combined.front()].name : s.name));
        if (!is_driver()) l.is_code &= s.is_code;           // (a group of both is data)
        l.combined.push_back(i);
    }
    if (!is_flat()) return;
    std::uint32_t next = first_address_ = plan_.section_alignment;
    for (LoadedSegment& l : loaded_) {
        l.address = next;
        next = up_to(next + l.size, plan_.section_alignment);
    }
}

std::size_t Program::number(std::size_t loaded) const {
    if (!is_for_windows_16()) return loaded + 1;
    const auto end = loaded_.begin() + static_cast<std::ptrdiff_t>(loaded);
    return static_cast<std::size_t>(std::count_if(loaded_.begin(), end, [](const LoadedSegment& l) { return l.size != 0; })) + 1;
}

void Program::begin_at(std::uint32_t address) {
    for (LoadedSegment& l : loaded_) l.address += address - first_address_;
    first_address_ = address;
}

Location Program::location(std::size_t module, std::size_t segment, std::uint32_t offset) const {
    const auto& placed = placed_[module][segment];
    if (!placed) return {};                 // (it was left out: what refers to it refers to nothing)
    const auto [combined, part] = *placed;
    const CombinedSegment& s = segments_[combined];
    return {s.loaded, s.offset + s.parts[part].offset + offset};
}

// Where the program begins to run.
std::optional<Location> Program::start() const {
    if (!plan_.start.empty()) {
        const Symbol* const s = symbol(plan_.start);
        return s == nullptr ? std::nullopt : location(*s);
    }
    for (std::size_t m = 0; m < modules_.size(); ++m) {
        const auto& start = modules_[m].start;
        if (!start) continue;
        std::optional<Location> at;
        if (start->target.kind == Reference::Kind::Segment) at = location(m, start->target.index, 0);
        else if (start->target.kind == Reference::Kind::External) at = location(external(m, start->target.index));
        if (at) at->offset += start->displacement;
        return at;
    }
    return std::nullopt;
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
