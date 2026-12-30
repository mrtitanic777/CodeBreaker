#include "build/front/listing_code.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <span>
#include <string_view>

namespace cb::build::front {
namespace {

using Item = ListedModule::Item;
using Operand = Instruction::Operand;
using Section = ObjectFile::Section;

// (the names whose values make an instruction of the 8087 an interrupt)
bool is_emulator_mark(const std::string& name) { return name.size() == 6 && name[0] == 'F' && (name[1] == 'I' || name[1] == 'J') && name.ends_with("RQQ"); }

bool is_listed(const Section& s) { return s.kind != Section::Kind::Debug && s.kind != Section::Kind::Directives; }

Instruction instruction_at(std::span<const std::uint8_t> code, std::size_t at, bool is_32) {
    Instruction i = read_instruction(code, at, is_32, true);
    if (!i.waits || !is_32) return i;
    // (in 32 bits FWAIT belongs to those only that have a name with it)
    constexpr std::array<std::string_view, 6> kWith = {"fstenv", "fstcw", "fsave", "fstsw", "fclex", "finit"};
    return std::ranges::find(kWith, i.name) != kWith.end() ? i : read_instruction(code, at, is_32, false);
}

// One function's way from its beginning to all that can be reached.
class Following {
public:
    Following(const ListedModule& module, ListedModule::Function& f) : module_(module), f_(f), code_(std::span(module.object().sections[static_cast<std::size_t>(f.section)].bytes).first(f.end)) {}

    std::set<std::uint32_t> labels;     // the places that something leads to

    void run() {
        ways_.push_back({f_.begin, 0});
        from_elsewhere();
        while (!ways_.empty() || !tables_.empty()) {
            if (!ways_.empty()) {
                const Way w = ways_.back();
                ways_.pop_back();
                follow(w);
            } else {
                const std::uint32_t at = *tables_.begin();
                tables_.erase(tables_.begin());
                if (known_tables_.insert(at).second) table(at);
            }
        }
        fill_gaps();
        for (auto& [at, item] : items_) f_.items.push_back(std::move(item));
        // (what leads into the middle of an instruction has no label)
        std::erase_if(labels, [&](std::uint32_t at) { return !items_.contains(at) || at == f_.begin; });
    }

private:
    struct Way {
        std::uint32_t at = 0;
        std::optional<std::int32_t> depth;
    };

    bool is_inside(std::uint32_t at) const { return at >= f_.begin && at < f_.end; }
    bool is_taken(std::uint32_t at) const {
        const auto next = items_.upper_bound(at);
        return next != items_.begin() && std::prev(next)->first + std::prev(next)->second.size > at;
    }
    void lead(std::uint32_t at, std::optional<std::int32_t> depth) {
        if (!is_inside(at)) return;
        labels.insert(at);
        ways_.push_back({at, depth});
    }

    // Handlers and filters are named by tables among the data.
    void from_elsewhere() {
        for (std::size_t s = 0; s < module_.object().sections.size(); ++s) {
            const int section = static_cast<int>(s);
            if (!is_listed(module_.object().sections[s])) continue;
            for (const auto& [at, r] : module_.references(section)) {
                if (section == f_.section && is_inside(at)) continue;
                const ListedModule::Goal g = module_.goal(section, *r);
                if (g.section == f_.section && g.at != f_.begin && r->kind != ObjectFile::Reference::Kind::Segment) lead(g.at, std::nullopt);
            }
        }
    }

    void follow(Way w) {
        while (is_inside(w.at) && !is_taken(w.at)) {
            Item item;
            item.at = w.at;
            item.code = instruction_at(code_, w.at, module_.is_32());
            if (item.code.length == 0) return;
            item.size = static_cast<std::uint32_t>(item.code.length);
            item.depth = w.depth;
            const std::uint32_t next = w.at + item.size;
            const std::optional<std::int32_t> depth = depth_behind(item, next);
            for (const Operand& o : item.code.operands) lead_from(item, o, depth);
            const Instruction::Flow flow = item.code.flow;
            items_.emplace(item.at, std::move(item));
            if (flow == Instruction::Flow::Jump || flow == Instruction::Flow::Return) return;
            w = {next, depth};
        }
    }
    void lead_from(const Item& item, const Operand& o, std::optional<std::int32_t> depth) {
        if (o.at < 0) return;
        const auto* const r = module_.reference(f_.section, item.at + static_cast<std::uint32_t>(o.at));
        if (r == nullptr) {
            if (o.kind == Operand::Kind::Target) lead(static_cast<std::uint32_t>(o.number), depth);
            return;
        }
        const ListedModule::Goal g = module_.goal(f_.section, *r);
        if (g.section != f_.section || !is_inside(g.at) || r->kind == ObjectFile::Reference::Kind::Segment) return;
        if (o.kind == Operand::Kind::Memory) {
            labels.insert(g.at);
            tables_.insert(g.at);
        } else if (g.at != f_.begin) {
            lead(g.at, std::nullopt);
        }
    }

    void table(std::uint32_t at) {
        for (std::uint32_t p = at; is_inside(p) && !is_taken(p) && (p == at || !known_tables_.contains(p));) {
            const auto* const r = module_.reference(f_.section, p);
            if (r == nullptr) return;
            Item item;
            item.at = p;
            item.size = static_cast<std::uint32_t>(ListedModule::width_of(*r));
            item.kind = Item::Kind::Address;
            p += item.size;
            if (const ListedModule::Goal g = module_.goal(f_.section, *r); g.section == f_.section) lead(g.at, std::nullopt);
            items_.emplace(item.at, std::move(item));
        }
    }

    // What nothing leads to: code all the same, when it is instructions up to the next one that is known.
    void fill_gaps() {
        for (std::uint32_t at = f_.begin; at < f_.end;) {
            if (const auto known = items_.find(at); known != items_.end()) {
                at += known->second.size;
                continue;
            }
            const auto next = items_.upper_bound(at);
            std::uint32_t end = next == items_.end() ? f_.end : next->first;
            if (const auto other = known_tables_.upper_bound(at); other != known_tables_.end()) end = std::min(end, *other);
            if (known_tables_.contains(at) || !in_line(at, end)) {
                Item item;
                item.at = at;
                item.size = end - at;
                item.kind = Item::Kind::Bytes;
                items_.emplace(at, std::move(item));
            }
            at = end;
        }
    }
    bool in_line(std::uint32_t at, std::uint32_t end) {
        std::vector<Item> made;
        while (at < end) {
            Item item;
            item.at = at;
            item.code = instruction_at(code_, at, module_.is_32());
            item.size = static_cast<std::uint32_t>(item.code.length);
            if (item.size == 0 || at + item.size > end) return false;
            at += item.size;
            made.push_back(std::move(item));
        }
        for (Item& item : made) {
            for (const Operand& o : item.code.operands)
                if (o.kind == Operand::Kind::Target && module_.reference(f_.section, item.at + static_cast<std::uint32_t>(o.at)) == nullptr && is_inside(static_cast<std::uint32_t>(o.number))) labels.insert(static_cast<std::uint32_t>(o.number));
            const std::uint32_t where = item.at;
            items_.emplace(where, std::move(item));
        }
        return true;
    }

    std::optional<std::int32_t> depth_behind(const Item& item, std::uint32_t next) const {
        if (!module_.is_32() || !item.depth) return std::nullopt;
        const std::string_view name = item.code.name;
        const std::vector<Operand>& operands = item.code.operands;
        const auto size = [&] {
            if (operands.empty() || operands[0].kind == Operand::Kind::Number) return 4;
            if (operands[0].kind == Operand::Kind::Memory) return operands[0].size;
            return operands[0].name.size() == 2 && operands[0].name[1] != 's' ? 2 : 4;
        };
        const bool is_first_esp = !operands.empty() && operands[0].kind == Operand::Kind::Register && operands[0].name == "esp";
        if (name == "push") return *item.depth + size();
        if (name == "pop") return is_first_esp ? std::nullopt : std::optional(*item.depth - size());
        if (name == "pusha") return *item.depth + 32;
        if (name == "popa") return *item.depth - 32;
        if (name == "pushf") return *item.depth + 4;
        if (name == "popf") return *item.depth - 4;
        if (name == "leave" || name == "enter") return std::nullopt;
        if (item.code.flow == Instruction::Flow::Call) return behind_call(item, next);
        if (!is_first_esp || name == "cmp" || name == "test") return item.depth;
        if ((name == "add" || name == "sub") && operands[1].kind == Operand::Kind::Number) return *item.depth + static_cast<std::int32_t>(name == "sub" ? operands[1].number : -operands[1].number);
        return std::nullopt;
    }
    std::optional<std::int32_t> behind_call(const Item& item, std::uint32_t next) const {
        const int symbol = module_.symbol_called(f_.section, item);
        const std::map<int, std::uint32_t>& taken = module_.notes().taken;
        if (const auto known = taken.find(symbol); known != taken.end()) return *item.depth - static_cast<std::int32_t>(known->second);
        if (symbol >= 0) {
            const std::string& name = module_.object().symbols[static_cast<std::size_t>(symbol)].name;
            if (name == "__chkstk") {
                const auto before = items_.lower_bound(item.at);
                if (before == items_.begin()) return std::nullopt;
                const Instruction& how_much = std::prev(before)->second.code;
                if (how_much.name != "mov" || how_much.operands[0].name != "eax" || how_much.operands[1].kind != Operand::Kind::Number) return std::nullopt;
                return *item.depth + static_cast<std::int32_t>(how_much.operands[1].number);
            }
            // _name@8; and the library's own take nothing
            const std::size_t mark = name.rfind('@');
            if (name.starts_with("_") && mark != std::string::npos && mark + 1 < name.size() && std::ranges::all_of(name.substr(mark + 1), [](unsigned char c) { return std::isdigit(c) != 0; })) return *item.depth - std::stoi(name.substr(mark + 1));
            if (name.starts_with("_") && name.find('?') == std::string::npos) return item.depth;
        }
        // Whoever takes the arguments away behind the call was not relieved of them.
        if (next + 2 < f_.end && (code_[next] == 0x83 || code_[next] == 0x81) && code_[next + 1] == 0xC4) return item.depth;
        return std::nullopt;
    }

    const ListedModule& module_;
    ListedModule::Function& f_;
    const std::span<const std::uint8_t> code_;
    std::map<std::uint32_t, Item> items_;
    std::vector<Way> ways_;
    std::set<std::uint32_t> tables_, known_tables_;     // places that are read
};

}  // namespace

ListedModule::ListedModule(ObjectFile made, const ListingNotes& notes, bool is_32) : object_(std::move(made)), notes_(notes), is_32_(is_32) {
    // (the descriptions of types that are thrown have a dot in their names)
    for (ObjectFile::Symbol& s : object_.symbols) std::ranges::replace(s.name, '.', '$');
    const ObjectFile& object = object_;
    const std::size_t count = object.sections.size();
    references_.resize(count);
    symbols_.resize(count);
    labels_.resize(count);
    functions_.resize(count);
    for (std::size_t s = 0; s < count; ++s)
        for (const Reference& r : object.sections[s].references)
            if (r.symbol < 0 || !is_emulator_mark(object.symbols[static_cast<std::size_t>(r.symbol)].name)) references_[s].emplace(r.at, &r);
    for (std::size_t i = 0; i < object.symbols.size(); ++i)
        if (const ObjectFile::Symbol& s = object.symbols[i]; s.kind == ObjectFile::Symbol::Kind::Defined) symbols_[static_cast<std::size_t>(s.section)].emplace(s.offset, static_cast<int>(i));
    name_data();
    for (const ListingNotes::Function& n : notes.functions) {
        const ObjectFile::Symbol& s = object.symbols[static_cast<std::size_t>(n.symbol)];
        Function f;
        f.notes = &n;
        f.section = s.section;
        f.begin = s.offset;
        f.end = s.offset + n.size;
        read(f);
        functions_[static_cast<std::size_t>(s.section)].push_back(std::move(f));
    }
    for (std::vector<Function>& all : functions_) std::ranges::sort(all, {}, &Function::begin);
}

int ListedModule::width_of(const Reference& r) {
    using Kind = Reference::Kind;
    switch (r.kind) {
    case Kind::Offset16: case Kind::Segment: case Kind::Relative16: case Kind::SectionIndex: return 2;
    default: return 4;
    }
}

const ObjectFile::Reference* ListedModule::reference(int section, std::uint32_t at) const {
    const auto& all = references(section);
    const auto known = all.find(at);
    return known == all.end() ? nullptr : known->second;
}

ListedModule::Goal ListedModule::goal(int section, const Reference& r) const {
    const std::vector<std::uint8_t>& bytes = object_.sections[static_cast<std::size_t>(section)].bytes;
    const std::size_t width = r.kind == Reference::Kind::FarPointer ? 2 : static_cast<std::size_t>(width_of(r));
    std::uint32_t there = 0;
    if (r.kind != Reference::Kind::Segment)
        for (std::size_t i = 0; i < width; ++i) there |= static_cast<std::uint32_t>(bytes.at(r.at + i)) << 8 * i;
    Goal g;
    g.symbol = r.symbol;
    g.section = r.section;
    g.at = there;
    if (r.symbol < 0) return g;
    g.plus = width == 2 ? static_cast<std::int16_t>(there) : static_cast<std::int32_t>(there);
    const ObjectFile::Symbol& s = object_.symbols[static_cast<std::size_t>(r.symbol)];
    if (s.kind != ObjectFile::Symbol::Kind::Defined) return g;
    g.section = s.section;
    g.at = s.offset + static_cast<std::uint32_t>(g.plus);
    return g;
}

int ListedModule::symbol_called(int section, const Item& item) const {
    if (item.code.operands.empty() || item.code.operands[0].at < 0) return -1;
    const Reference* const r = reference(section, item.at + static_cast<std::uint32_t>(item.code.operands[0].at));
    return r == nullptr ? -1 : r->symbol;
}

ListedModule::Name ListedModule::name_of(const Goal& g) const {
    if (g.symbol < 0) return g.section < 0 ? Name{"DGROUP"} : name_at(g.section, g.at);
    if (g.plus != 0 && g.section >= 0)
        if (const std::string* const known = label_at(g.section, g.at)) return {*known};
    return {object_.symbols[static_cast<std::size_t>(g.symbol)].name, g.plus};
}

ListedModule::Name ListedModule::name_at(int section, std::uint32_t at) const {
    if (const std::string* const known = label_at(section, at)) return {*known};
    // The nearest name before it.
    const auto& labels = labels_[static_cast<std::size_t>(section)];
    const auto& symbols = symbols_[static_cast<std::size_t>(section)];
    const auto label = labels.upper_bound(at);
    const auto symbol = symbols.upper_bound(at);
    if (symbol != symbols.begin() && (label == labels.begin() || std::prev(label)->first <= std::prev(symbol)->first))
        return {object_.symbols[static_cast<std::size_t>(std::prev(symbol)->second)].name, at - std::prev(symbol)->first};
    if (label != labels.begin()) return {std::prev(label)->second, at - std::prev(label)->first};
    return {"$", at};       // (a section without any name: never)
}

std::vector<int> ListedModule::symbols_at(int section, std::uint32_t at) const {
    std::vector<int> all;
    const auto [first, last] = symbols_[static_cast<std::size_t>(section)].equal_range(at);
    for (auto i = first; i != last; ++i) all.push_back(i->second);
    return all;
}

const std::string* ListedModule::label_at(int section, std::uint32_t at) const {
    const auto& all = labels_[static_cast<std::size_t>(section)];
    const auto known = all.find(at);
    return known == all.end() ? nullptr : &known->second;
}

std::uint32_t ListedModule::next_name(int section, std::uint32_t at, std::uint32_t end) const {
    const auto& labels = labels_[static_cast<std::size_t>(section)];
    const auto& symbols = symbols_[static_cast<std::size_t>(section)];
    if (const auto next = labels.upper_bound(at); next != labels.end()) end = std::min(end, next->first);
    if (const auto next = symbols.upper_bound(at); next != symbols.end()) end = std::min(end, next->first);
    return end;
}

void ListedModule::label(int section, std::uint32_t at, const char* kind) {
    auto& all = labels_[static_cast<std::size_t>(section)];
    if (!all.contains(at)) all.emplace(at, kind + std::to_string(++number_));
}

// Texts and numbers have no names of their own: code and tables lead to a place in their section.
void ListedModule::name_data() {
    for (std::size_t s = 0; s < object_.sections.size(); ++s) {
        if (!is_listed(object_.sections[s])) continue;
        for (const auto& [at, r] : references_[s]) {
            if (r->symbol >= 0 || r->section < 0 || r->kind == Reference::Kind::Segment) continue;
            const auto section = static_cast<std::size_t>(r->section);
            const Section& in = object_.sections[section];
            std::uint32_t to = std::min(goal(static_cast<int>(s), *r).at, in.size());
            const char* kind = "$S";
            if (section < notes_.values.size()) {
                const auto next = notes_.values[section].upper_bound(to);
                if (next != notes_.values[section].begin()) {
                    const auto& [begin, value] = *std::prev(next);
                    if (to < begin + value.size) {
                        to = begin;
                        kind = value.kind == ListingNotes::Value::Kind::Text ? "$SG" : "$T";
                    }
                }
            }
            label(r->section, to, kind);
        }
    }
}

void ListedModule::read(Function& f) {
    Following way(*this, f);
    way.run();
    for (const std::uint32_t at : way.labels) label(f.section, at, "$L");
}

std::string readable_name(const std::string& decorated) {
    if (!decorated.starts_with('?')) return {};
    struct Special {
        std::string_view code, name;
    };
    constexpr std::array<Special, 38> kSpecials = {{
        {"??_7", "`vftable'"}, {"??_8", "`vbtable'"}, {"??_C", "`string'"}, {"??_D", "`vbase destructor'"}, {"??_E", "`vector deleting destructor'"}, {"??_G", "`scalar deleting destructor'"}, {"??_9", "`vcall'"},
        {"??2", "operator new"}, {"??3", "operator delete"}, {"??4", "operator="}, {"??5", "operator>>"}, {"??6", "operator<<"}, {"??7", "operator!"}, {"??8", "operator=="}, {"??9", "operator!="},
        {"??A", "operator[]"}, {"??C", "operator->"}, {"??D", "operator*"}, {"??E", "operator++"}, {"??F", "operator--"}, {"??G", "operator-"}, {"??H", "operator+"}, {"??I", "operator&"},
        {"??K", "operator/"}, {"??L", "operator%"}, {"??M", "operator<"}, {"??N", "operator<="}, {"??O", "operator>"}, {"??P", "operator>="}, {"??Q", "operator,"}, {"??R", "operator()"}, {"??S", "operator~"},
        {"??T", "operator^"}, {"??U", "operator|"}, {"??X", "operator*="}, {"??Y", "operator+="}, {"??Z", "operator-="}, {"??_5", "operator|="},
    }};
    if (decorated.starts_with("??_C")) return "`string'";
    const bool is_constructor = decorated.starts_with("??0"), is_destructor = decorated.starts_with("??1");
    std::string name;
    std::size_t at = 1;
    if (is_constructor || is_destructor) {
        at = 3;
    } else if (decorated.starts_with("??")) {
        const auto known = std::ranges::find_if(kSpecials, [&](const Special& s) { return decorated.starts_with(s.code); });
        if (known == kSpecials.end()) return {};
        name = known->name;
        at = known->code.size();
    }
    // The names up to @@, the innermost first. (One with a template's arguments, or that stands for an earlier one, would need all of the decoration read.)
    std::vector<std::string> parts;
    while (at < decorated.size() && decorated[at] != '@') {
        const std::size_t end = decorated.find('@', at);
        if (end == std::string::npos || decorated[at] == '?' || std::isdigit(static_cast<unsigned char>(decorated[at])) != 0) return {};
        parts.push_back(decorated.substr(at, end - at));
        at = end + 1;
    }
    if (is_constructor || is_destructor) {
        if (parts.empty()) return {};
        name = (is_destructor ? "~" : "") + parts.front();
    }
    std::string all;
    for (auto p = parts.rbegin(); p != parts.rend(); ++p) all += (all.empty() ? "" : "::") + *p;
    if (name.empty()) return all;
    return all.empty() ? name : all + "::" + name;
}

}  // namespace cb::build::front
