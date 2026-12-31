#include "build/front/cplusplus/class_layout.hpp"

#include <algorithm>
#include <ranges>
#include <utility>

#include "build/front/layout.hpp"

namespace cb::build::front::cplusplus {
namespace {

using Class = const ClassDeclaration*;

Class class_of(const BaseClass& base) {
    return static_cast<const ClassType*>(base.type)->declaration;
}

bool has_function_table(const ClassDeclaration& c) {
    return c.vtable_pointer >= 0 || std::ranges::any_of(c.bases, [](const BaseClass& b) {
               return !b.is_virtual && has_function_table(*class_of(b));
           });
}
bool has_base_table(const ClassDeclaration& c) {
    return c.vbase_pointer >= 0 || std::ranges::any_of(c.bases, [](const BaseClass& b) {
               return !b.is_virtual && has_base_table(*class_of(b));
           });
}

void visit_functions(const ClassDeclaration& c, const auto& visit) {
    for (Declaration* d : c.in_order)
        if (auto* f = as<FunctionDeclaration>(d)) visit(*f);
}

// Whether one class is a base of another, however far.
bool is_base(const ClassDeclaration& base, const ClassDeclaration& of) {
    return std::ranges::any_of(of.bases,
                               [&](const BaseClass& b) { return class_of(b) == &base || is_base(base, *class_of(b)); });
}

FunctionDeclaration* own_override(const ClassDeclaration& c, const FunctionDeclaration& base) {
    FunctionDeclaration* found = nullptr;
    visit_functions(c, [&](FunctionDeclaration& f) {
        if (found == nullptr && overrides(f, base)) found = &f;
    });
    return found;
}

// The virtual functions of all bases, a base's before those of the ones after it.
void visit_base_functions(const ClassDeclaration& c, const auto& visit) {
    for (const BaseClass& b : c.bases) {
        visit_functions(*class_of(b), [&](FunctionDeclaration& f) {
            if (f.is_virtual) visit(f);
        });
        visit_base_functions(*class_of(b), visit);
    }
}

// Virtual functions of one name stand together where the first of them is, the last declared first.
std::vector<FunctionDeclaration*> in_table_order(const std::vector<FunctionDeclaration*>& declared) {
    std::vector<FunctionDeclaration*> out;
    for (FunctionDeclaration* f : declared) {
        const auto same_name = std::ranges::find_if(out, [&](const FunctionDeclaration* o) {
            return o->name == f->name && o->special == f->special && o->op == f->op;
        });
        out.insert(same_name, f);
    }
    return out;
}

std::uint32_t round_up(std::uint32_t offset, std::uint32_t alignment) {
    return (offset + alignment - 1) / alignment * alignment;
}

// The bases that are not virtual in the order of their places: those with virtual functions come first.
std::vector<const BaseClass*> plain_bases(const ClassDeclaration& c) {
    std::vector<const BaseClass*> plain;
    for (const BaseClass& b : c.bases)
        if (!b.is_virtual) plain.push_back(&b);
    std::ranges::stable_partition(plain, [](const BaseClass* b) { return has_function_table(*class_of(*b)); });
    return plain;
}

// Whether an object with nothing in it is at the start of a class.
bool begins_empty(const ClassDeclaration& c) {
    if (c.without_virtual_bases.size == 0) return true;
    // (a table's pointer of its own before the base does not count)
    const std::vector<const BaseClass*> plain = plain_bases(c);
    return !plain.empty() && begins_empty(*class_of(*plain.front()));
}
// Which functions take a base's place, and are virtual by that.
bool finds_overrides(ClassDeclaration& c) {
    bool adds = false;
    visit_functions(c, [&](FunctionDeclaration& f) {
        visit_base_functions(c, [&](FunctionDeclaration& base) {
            if (f.overrides == nullptr && overrides(f, base)) f.overrides = &base;
        });
        f.is_virtual |= f.overrides != nullptr;
        c.has_virtual_functions |= f.is_virtual;
        adds |= f.is_virtual && f.overrides == nullptr;
    });
    for (const BaseClass& b : c.bases) c.has_virtual_functions |= class_of(b)->has_virtual_functions;
    return adds;
}

} // namespace

Inheritance inheritance_of(const ClassDeclaration& c) {
    // (a base behind a table's pointer has another address than the object, as a second base has)
    const bool moved = std::ranges::any_of(c.bases, [](const BaseClass& b) { return b.offset != 0; });
    Inheritance how = c.bases.size() > 1 || moved ? Inheritance::Multiple : Inheritance::Single;
    for (const BaseClass& b : c.bases)
        how = std::max(how, b.is_virtual ? Inheritance::Virtual : inheritance_of(*class_of(b)));
    return how;
}

namespace {

// Whether the parameters are written so that one function takes the other's place. Microsoft's compilers say nothing when
// they are not: f(int) beside a virtual f(const int), and f(int*) beside f(int[]), are functions of their own.
bool are_written_alike(const FunctionType& a, const FunctionType& b) {
    const auto as_written = [](const FunctionType& f) { return f.written.empty() ? f.parameters : f.written; };
    return take_the_same(a, b) && std::ranges::equal(as_written(a), as_written(b), [](QualifiedType x, QualifiedType y) {
        return (x->kind == TypeKind::Array) == (y->kind == TypeKind::Array) && x->is_function() == y->is_function();
    });
}

} // namespace

bool overrides(const FunctionDeclaration& function, const FunctionDeclaration& base) {
    if (&function == &base || !base.is_virtual || function.is_static_member) return false;
    if (function.special != base.special) return false;
    if (function.special == SpecialMember::Destructor) return true;
    const FunctionType& a = *function.type_in_source();
    const FunctionType& b = *base.type_in_source();
    if (function.special == SpecialMember::Conversion && a.result != b.result) return false;
    return function.name == base.name && function.op == base.op && a.parameters == b.parameters && are_written_alike(a, b) &&
           a.variadic == b.variadic && a.of_this.is_const == b.of_this.is_const &&
           a.of_this.is_volatile == b.of_this.is_volatile && function.is_for_far == base.is_for_far;
}

namespace {

// The virtual bases, each base's before itself.
std::vector<Class> find_virtual_bases(const ClassDeclaration& c) {
    std::vector<Class> out;
    const auto add = [&](Class b) {
        if (std::ranges::find(out, b) == out.end()) out.push_back(b);
    };
    for (const BaseClass& b : c.bases) {
        for (const Class inner : find_virtual_bases(*class_of(b))) add(inner);
        if (b.is_virtual) add(class_of(b));
    }
    return out;
}

// The class of the last base or member, as the compiler goes through them: bases, members, virtual bases.
Class last_part(const ClassDeclaration& c) {
    if (const std::vector<Class> at_end = find_virtual_bases(c); !at_end.empty()) return at_end.back();
    for (const Declaration* d : std::views::reverse(c.in_order)) {
        const auto* const field = as<FieldDeclaration>(d);
        if (field == nullptr) continue;
        const Type* type = field->type.type;
        while (const auto* const array = as<ArrayType>(type)) type = array->element.type;
        if (const auto* const inner = as<ClassType>(type)) return inner->declaration;
    }
    const std::vector<const BaseClass*> plain = plain_bases(c);
    return plain.empty() ? nullptr : class_of(*plain.back());
}
bool ends_empty(const ClassDeclaration& c) {
    const Class last = last_part(c);
    return c.without_virtual_bases.size == 0 || (last != nullptr && ends_empty(*last));
}
// Two objects with nothing in them may not have the same place: where a base begins with one and the last part of the
// base before it ends with one, there is a gap. (Members that are numbers do not count, though they lie between.)
bool needs_gap(Class before, const ClassDeclaration& next) {
    return before != nullptr && begins_empty(next) && ends_empty(*before);
}

const VirtualBasePlace* place_of(const ClassDeclaration& c, Class virtual_base) {
    const auto found = std::ranges::find(c.virtual_bases, virtual_base, &VirtualBasePlace::type);
    return found == c.virtual_bases.end() ? nullptr : &*found;
}

// A class and its bases that are not virtual.
void visit_part(const ClassDeclaration& c, const auto& visit) {
    visit(c);
    for (const BaseClass& b : c.bases)
        if (!b.is_virtual) visit_part(*class_of(b), visit);
}

// Whether a virtual function has its place in a table of a virtual base alone.
bool only_in_virtual_base(const FunctionDeclaration& f) {
    bool elsewhere = f.overrides == nullptr;
    for (const BaseClass& b : f.of->bases) {
        if (b.is_virtual) continue;
        visit_part(*class_of(b), [&](const ClassDeclaration& part) {
            visit_functions(part, [&](FunctionDeclaration& other) {
                elsewhere |= overrides(f, other) && !only_in_virtual_base(other);
            });
        });
    }
    return !elsewhere;
}

// A class with a constructor or destructor of its own that takes the place of a virtual base's function: while it runs
// in a larger object, the base is not where the function expects it. (Its destructor alone does not count.)
bool needs_displacement(const ClassDeclaration& c, const ClassDeclaration& virtual_base) {
    for (const BaseClass& b : c.bases)
        if (const VirtualBasePlace* const p = place_of(*class_of(b), &virtual_base);
            p != nullptr && p->has_displacement)
            return true;
    if (!c.has_displacements || (!c.has_constructor && !c.has_destructor)) return false;
    bool found = false;
    // (only what is in its own tables: a virtual base of its own has a word itself)
    visit_part(virtual_base, [&](const ClassDeclaration& part) {
        visit_functions(part, [&](FunctionDeclaration& f) {
            found |= f.is_virtual && f.special != SpecialMember::Destructor && !only_in_virtual_base(f) &&
                     own_override(c, f) != nullptr;
        });
    });
    return found;
}

} // namespace

void lay_out(ClassDeclaration& c, const TypeTable& types) {
    const Target& target = types.target();
    const bool adds_functions = finds_overrides(c);
    const auto pointer = static_cast<std::uint32_t>(target.pointer_size(target.of_data(c.distance)));
    const auto number = static_cast<std::uint32_t>(target.int_size());
    const int packing = c.packing != 0 ? c.packing : target.packing;
    FieldPlacer placer(types, c.key == ClassKey::Union, packing);

    std::vector<BaseClass*> plain;
    for (BaseClass& b : c.bases)
        if (!b.is_virtual) plain.push_back(&b);
    // (those with virtual functions come first)
    const auto others =
        std::ranges::stable_partition(plain, [](const BaseClass* b) { return has_function_table(*class_of(*b)); });
    const bool own_functions = others.begin() == plain.begin() && adds_functions;

    Class before = nullptr;
    const BaseClass* last_filled = nullptr;
    std::uint32_t bases_end = 0; // where a pointer to the virtual bases goes
    for (BaseClass* b : plain) {
        const Class base = class_of(*b);
        const bool gap = needs_gap(before, *base);
        if (gap) placer.place(Layout{1, 1});
        b->offset = placer.place(base->without_virtual_bases);
        // (behind the one that is written last, wherever that is, and that has something in it or a gap before it)
        if ((gap || base->without_virtual_bases.size != 0) && b >= last_filled) {
            last_filled = b;
            bases_end = placer.so_far().size;
        }
        before = base;
    }
    const std::vector<Class> at_end = find_virtual_bases(c);
    const bool own_bases = !at_end.empty() && !has_base_table(c);

    for (Declaration* d : c.in_order)
        if (auto* const field = as<FieldDeclaration>(d)) placer.place(*field);

    // The pointers to the tables are put in at last: what is behind one moves by a multiple of the class's alignment.
    // In 16-bit code it moves by the pointer's size and is no longer aligned.
    Layout plain_part = placer.so_far();
    const std::uint32_t hidden = target.is_16() ? 1 : std::min(pointer, static_cast<std::uint32_t>(packing));
    const std::uint32_t unit = target.is_16() ? 1 : plain_part.alignment;
    if (own_functions || own_bases) plain_part.alignment = std::max(plain_part.alignment, hidden);
    const auto pushed = [&](std::uint32_t by) { return round_up(by, unit); };
    const auto move_fields = [&](std::uint32_t by) {
        for (Declaration* d : c.in_order)
            if (auto* const field = as<FieldDeclaration>(d)) field->offset += by;
        plain_part.size += by;
    };
    if (own_bases) {
        const std::uint32_t at = round_up(bases_end, hidden);
        c.vbase_pointer = static_cast<int>(at);
        const std::uint32_t by = pushed(at + pointer - bases_end);
        for (BaseClass* b : plain)
            if (b->offset >= bases_end) b->offset += by; // (an empty one)
        move_fields(by);
    }
    if (own_functions) {
        const std::uint32_t by = pushed(pointer);
        c.vtable_pointer = 0;
        for (BaseClass* b : plain) b->offset += by;
        if (own_bases) c.vbase_pointer += static_cast<int>(by);
        move_fields(by);
    }
    // (an empty class takes a byte where it is an object, and none where it is a base)
    c.without_virtual_bases = {round_up(plain_part.size, plain_part.alignment), plain_part.alignment};

    std::uint32_t end = c.without_virtual_bases.size, alignment = c.without_virtual_bases.alignment;
    FieldPlacer whole(types, false, packing);
    whole.start_at(c.without_virtual_bases);
    c.virtual_bases.clear();
    // (when the last member is a bit field there is room for another number of its type before everything placed here)
    const auto place_behind = [&](const Layout& what) {
        whole.place(Layout{placer.bits_size(), 1});
        return whole.place(what);
    };
    before = nullptr;
    for (const Class b : at_end) {
        const bool has_displacement = needs_displacement(c, *b);
        if (needs_gap(std::exchange(before, b), *b)) place_behind(Layout{number, number});
        if (has_displacement) place_behind(Layout{number, number});
        c.virtual_bases.push_back({b, place_behind(b->without_virtual_bases), has_displacement});
        end = c.virtual_bases.back().offset + b->without_virtual_bases.size;
        alignment = std::max(alignment, b->without_virtual_bases.alignment);
    }
    // (a base's table that is used goes on with what it does not have)
    const auto from =
        std::ranges::find_if(c.bases, [](const BaseClass& b) { return !b.is_virtual && has_base_table(*class_of(b)); });
    if (from != c.bases.end()) {
        const std::vector<VirtualBasePlace>& has = class_of(*from)->virtual_bases;
        std::ranges::stable_sort(c.virtual_bases, {}, [&](const VirtualBasePlace& p) {
            return std::ranges::find(has, p.type, &VirtualBasePlace::type) - has.begin();
        });
    }
    for (BaseClass& b : c.bases)
        if (b.is_virtual) b.offset = place_of(c, class_of(b))->offset;
    c.layout = {std::max(end, 1u), alignment};
    // (as a base it is aligned as with its virtual bases)
    c.without_virtual_bases.alignment = alignment;
    if (!c.inheritance_is_fixed) c.inheritance = inheritance_of(c);

    // Its place in the table of the class that declared it first.
    const Class first =
        plain.empty() || !has_function_table(*class_of(*plain.front())) ? nullptr : class_of(*plain.front());
    if (first != nullptr) c.vtable = first->vtable;
    for (FunctionDeclaration*& inherited : c.vtable)
        if (FunctionDeclaration* const own = own_override(c, *inherited)) inherited = own;
    std::vector<FunctionDeclaration*> added;
    visit_functions(c, [&](FunctionDeclaration& f) {
        if (f.overrides != nullptr)
            f.vtable_slot = f.overrides->vtable_slot;
        else if (f.is_virtual)
            added.push_back(&f);
    });
    for (FunctionDeclaration* f : in_table_order(added)) {
        f->vtable_slot = static_cast<int>(c.vtable.size());
        c.vtable.push_back(f);
    }
    c.is_abstract = false;
    for (const VirtualTable& t : virtual_tables(c, target))
        for (const VirtualEntry& e : t.entries) c.is_abstract |= e.function->is_pure;
}

std::uint32_t virtual_base_offset(const ClassDeclaration& c, const ClassDeclaration& base) {
    return place_of(c, &base)->offset;
}

namespace {

// Visits a part of an object of class `whole` and all bases in it.
void visit_parts(const ClassDeclaration& whole, const BasePart& part, const auto& visit) {
    visit(part);
    for (const BaseClass& b : part.type->bases) {
        const std::uint32_t at = b.is_virtual ? place_of(whole, class_of(b))->offset : part.offset + b.offset;
        visit_parts(whole, BasePart{class_of(b), at, b.is_virtual ? class_of(b) : part.in}, visit);
    }
}

bool has_part(const ClassDeclaration& whole, const BasePart& in, const BasePart& part) {
    bool found = false;
    visit_parts(whole, in, [&](const BasePart& p) { found |= p == part; });
    return found;
}

// A table of either kind in an object: whose it is, and what it is called.
struct TablePointer {
    std::vector<Class> name;
    Class next = nullptr;                  // what the name gets when it is not enough
    Class owner = nullptr;                 // the outermost class that has it as its own
    std::uint32_t offset = 0;              // from the start of the object, or of the virtual base it is in
    Class in = nullptr;                    // that virtual base
    std::uint32_t in_class = 0;            // from the start of the class that began it
    Distance distance = Distance::Default; // of that class
};

// Two tables of one name are told apart by the class each comes through.
void tell_apart(std::vector<TablePointer>& tables) {
    for (bool changed = true; changed;) {
        changed = false;
        const std::vector<TablePointer> before = tables;
        for (TablePointer& t : tables) {
            const auto alike = std::ranges::count(before, t.name, &TablePointer::name);
            if (alike < 2 || t.next == nullptr) continue;
            t.name.push_back(std::exchange(t.next, nullptr));
            changed = true;
        }
    }
}

std::vector<TablePointer> table_pointers(const ClassDeclaration& c, int ClassDeclaration::* own) {
    std::vector<TablePointer> out;
    if (c.*own >= 0)
        out.push_back(
            {{}, &c, &c, static_cast<std::uint32_t>(c.*own), nullptr, static_cast<std::uint32_t>(c.*own), c.distance});
    std::vector<Class> seen;
    for (const BaseClass& b : c.bases) {
        const Class base = class_of(b);
        std::vector<Class> in_it;
        for (TablePointer t : table_pointers(*base, own)) {
            if (t.in == nullptr && b.is_virtual) t.in = base;
            if (t.in != nullptr) {
                in_it.push_back(t.in);
                if (std::ranges::find(seen, t.in) != seen.end()) continue;
            } else {
                t.offset += b.offset;
            }
            if (t.name.empty() || t.name.back() != base) t.next = base;
            out.push_back(std::move(t));
        }
        seen.insert(seen.end(), in_it.begin(), in_it.end());
    }
    // (the first that is in no virtual base is the class's own now)
    const auto first = std::ranges::find(out, nullptr, &TablePointer::in);
    if (first != out.end()) first->owner = &c;
    tell_apart(out);
    return out;
}

std::uint32_t offset_in(const ClassDeclaration& c, const TablePointer& t) {
    return t.offset + (t.in != nullptr ? place_of(c, t.in)->offset : 0);
}

std::vector<TablePointer> in_place_order(const ClassDeclaration& c, int ClassDeclaration::* own) {
    std::vector<TablePointer> out = table_pointers(c, own);
    std::ranges::stable_sort(out, {}, [&](const TablePointer& t) { return offset_in(c, t); });
    return out;
}

// The function that is called in an object of class `whole` for one that `part` has in its table.
struct Overrider {
    FunctionDeclaration* function = nullptr;
    BasePart part;
};
Overrider final_overrider(const ClassDeclaration& whole, const BasePart& part, FunctionDeclaration& function) {
    Overrider found{&function, part};
    visit_parts(whole, BasePart{&whole}, [&](const BasePart& p) {
        if (p == found.part || !has_part(whole, p, found.part)) return;
        if (FunctionDeclaration* const f = own_override(*p.type, function)) found = {f, p};
    });
    return found;
}

// Whether a function of c or a base is entered through the word before a virtual base. A class has the entries for it
// from its first base that has it; what comes in by another base goes without, wrong as that is while constructors run.
bool uses_displacement(const ClassDeclaration& c, const ClassDeclaration& virtual_base, const FunctionDeclaration& f) {
    if (f.of == &c) return place_of(c, &virtual_base)->has_displacement;
    for (const BaseClass& b : c.bases) {
        const Class base = class_of(b);
        if (base == &virtual_base) return false;
        if (place_of(*base, &virtual_base) == nullptr) continue;
        return (base == f.of || is_base(*f.of, *base)) && uses_displacement(*base, virtual_base, f);
    }
    return false;
}

} // namespace

Place this_place(const FunctionDeclaration& function) {
    if (function.overrides == nullptr) return {};
    for (const TablePointer& t : in_place_order(*function.of, &ClassDeclaration::vtable_pointer))
        for (const FunctionDeclaration* f : t.owner->vtable)
            if (f == &function || overrides(function, *f)) return {t.in, t.offset};
    return {};
}

std::uint32_t this_offset(const FunctionDeclaration& function) {
    const Place p = this_place(function);
    return p.offset + (p.in != nullptr ? place_of(*function.of, p.in)->offset : 0);
}

Distance table_distance(const FunctionDeclaration& function) {
    for (const TablePointer& t : in_place_order(*function.of, &ClassDeclaration::vtable_pointer))
        for (const FunctionDeclaration* f : t.owner->vtable)
            if (f == &function || overrides(function, *f)) return t.distance;
    return Distance::Default;
}

std::optional<VirtualBasePointer> virtual_base_pointer(const ClassDeclaration& c) {
    for (const TablePointer& t : table_pointers(c, &ClassDeclaration::vbase_pointer))
        if (t.in == nullptr) return VirtualBasePointer{t.offset, t.offset - t.in_class, t.distance};
    return std::nullopt;
}

std::vector<BasePart> parts_of(const ClassDeclaration& c) {
    std::vector<BasePart> out;
    visit_parts(c, BasePart{&c}, [&](const BasePart& p) {
        if (std::ranges::find(out, p) == out.end()) out.push_back(p);
    });
    return out;
}

std::vector<VirtualTable> virtual_tables(const ClassDeclaration& c, const Target& target) {
    const std::int32_t word = target.int_size();
    std::vector<VirtualTable> out;
    for (const TablePointer& t : in_place_order(c, &ClassDeclaration::vtable_pointer)) {
        VirtualTable table{t.name, offset_in(c, t), {}, t.distance};
        const VirtualBasePlace* const in = t.in != nullptr ? place_of(c, t.in) : nullptr;
        for (FunctionDeclaration* f : t.owner->vtable) {
            const Overrider o = final_overrider(c, BasePart{t.owner, table.offset}, *f);
            VirtualEntry entry{o.function, 0, std::nullopt};
            const bool from_outside = in != nullptr && !has_part(c, BasePart{in->type, in->offset}, o.part);
            if (o.part.type != t.owner || o.part.offset != table.offset) {
                const std::uint32_t expected = o.part.offset + this_offset(*o.function);
                entry.adjust = static_cast<std::int32_t>(table.offset - expected);
            }
            if (from_outside && uses_displacement(c, *t.in, *o.function))
                entry.displacement = -word - static_cast<std::int32_t>(t.offset);
            table.entries.push_back(entry);
        }
        out.push_back(std::move(table));
    }
    return out;
}

std::vector<VirtualBaseTable> virtual_base_tables(const ClassDeclaration& c) {
    std::vector<VirtualBaseTable> out;
    for (const TablePointer& t : in_place_order(c, &ClassDeclaration::vbase_pointer)) {
        VirtualBaseTable table{t.name, offset_in(c, t), {}, t.distance};
        table.entries.push_back(-static_cast<std::int32_t>(t.in_class));
        for (const VirtualBasePlace& v : t.owner->virtual_bases)
            table.entries.push_back(static_cast<std::int32_t>(place_of(c, v.type)->offset - table.offset));
        out.push_back(std::move(table));
    }
    return out;
}

} // namespace cb::build::front::cplusplus
