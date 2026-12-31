// l2/memory.cpp -- what a function's L2 leaves open about the memory it reads and writes.
#include "l2/memory.hpp"

#include <charconv>
#include <optional>
#include <string>
#include <utility>

namespace cb::translate::l2 {

namespace {

const ir::PtrType* pointer(const ir::TypeP& type) { return type ? std::get_if<ir::PtrType>(&type->body) : nullptr; }

const ir::Node* bare(const ir::Node* n) {
    while (const auto* p = ir::get<ir::Paren>(n)) n = p->x;
    return n;
}

// What stands for a place in memory, and one step from it to what it is a part of; `through`: that is a pointer the place is reached by.
struct Step {
    const ir::Node* of = nullptr;
    bool through = false;
};
std::optional<Step> step(const ir::Node* n) {
    if (const auto* u = ir::get<ir::Unary>(n); u != nullptr && u->op == "*") return Step{bare(u->x), true};
    if (const auto* i = ir::get<ir::Index>(n)) {
        const ir::Node* arr = bare(i->arr);
        return Step{arr, arr != nullptr && pointer(arr->type) != nullptr};
    }
    if (const auto* s = ir::get<ir::Select>(n)) return Step{bare(s->obj), false};
    return std::nullopt;
}
// The pointer a place is reached by; null for a part of a variable, or of what is read already (`(*p).f_2`, with the read stated on `*p`).
const ir::Node* base_pointer(const ir::Node* place) {
    for (const ir::Node* n = place; n != nullptr;) {
        const std::optional<Step> s = step(n);
        if (!s) return nullptr;
        if (s->through) return s->of;
        n = s->of;
        if (n != nullptr && n->access) return nullptr;
    }
    return nullptr;
}

class Walk {
public:
    MemoryFacts facts;

    // `place`: the parent names this node only to say where it is (`&` of it, or a part of it), and reads nothing itself.
    void visit(const ir::Node* n, bool written, bool place) {
        if (n == nullptr) return;
        const std::optional<Step> s = step(n);
        if (n->access) {
            ++(written ? facts.writes : facts.reads);
            stated(*n, written);
        } else if (s && !place) {
            const ir::Node* p = base_pointer(n);
            if (p != nullptr && n != called_) facts.open.push_back({n, Open::NoAccess, written});
        }
        if (const auto* a = ir::get<ir::Assign>(n)) {
            visit(a->target, true, false);
            visit(a->value, false, false);
            return;
        }
        if (const auto* c = ir::get<ir::Call>(n)) called_ = bare(c->target);   // (`(*f)()`: the code a pointer points to is called, not read)
        const auto* unary = ir::get<ir::Unary>(n);
        const bool address = unary != nullptr && unary->op == "&";
        for (const ir::Node* k : ir::children(*n)) {
            const bool part = s && !s->through && bare(k) == s->of;
            visit(k, false, address || part || (place && ir::get<ir::Paren>(n) != nullptr));
        }
    }

private:
    // An offset alone, a number: called a far pointer, its segment is lost.
    static bool offset(const ir::Node* p) {
        while (const auto* c = ir::get<ir::Cast>(p)) p = bare(c->x);
        return ir::get<ir::Lit>(p) != nullptr;
    }

    const ir::Node* called_ = nullptr;   // what the call being looked at calls (its target comes first)

    void stated(const ir::Node& n, bool written) {
        const ir::Access& a = *n.access;
        const ir::Node* p = base_pointer(&n);
        const ir::PtrType* type = p != nullptr ? pointer(p->type) : nullptr;
        if (a.space == ir::AddressSpace::Near) {
            if (!a.segment || *a.segment == ir::SegmentRef{ir::SegmentRegister::Unknown}) {
                facts.open.push_back({&n, Open::NoSegment, written});
            } else if (type != nullptr && type->space == ir::AddressSpace::Near && type->seg != a.segment &&
                       type->seg != ir::SegmentRef{ir::SegmentRegister::Unknown}) {   // (a pointer used in several segments says so)
                facts.open.push_back({&n, Open::OtherSegment, written});
            } else if (type != nullptr && type->space == ir::AddressSpace::Far && offset(p)) {
                facts.open.push_back({&n, Open::OtherSegment, written});
            }
        }
        std::size_t bytes = bytes_of(n.type);
        if (bytes == 0 && ir::get<ir::Unary>(&n) != nullptr && type != nullptr) bytes = bytes_of(type->to);
        if (bytes != 0 && bytes != a.bytes) facts.open.push_back({&n, Open::OtherSize, written});
    }
};

}  // namespace

std::string_view to_text(Open open) {
    switch (open) {
        case Open::NoAccess: return "a read or write nothing is said of";
        case Open::NoSegment: return "no segment";
        case Open::OtherSegment: return "another segment than the pointer's type says";
        case Open::OtherSize: return "another size than the value's type says";
    }
    return "";
}

std::size_t bytes_of(const ir::TypeP& type) {
    if (!type) return 0;
    if (const auto* p = std::get_if<ir::PrimType>(&type->body)) {
        switch (p->prim) {
            case ir::Prim::Bool: case ir::Prim::I8: case ir::Prim::U8: case ir::Prim::Char: return 1;
            case ir::Prim::I16: case ir::Prim::U16: return 2;
            case ir::Prim::I32: case ir::Prim::U32: case ir::Prim::F32: return 4;
            case ir::Prim::I64: case ir::Prim::U64: case ir::Prim::F64: return 8;
            case ir::Prim::F80: return 10;
        }
        return 0;
    }
    const auto wide = [](ir::AddressSpace space) -> std::size_t { return space == ir::AddressSpace::Near ? 2 : 4; };
    if (const auto* p = std::get_if<ir::PtrType>(&type->body)) return wide(p->space);
    if (const auto* p = std::get_if<ir::FnPtrType>(&type->body)) return wide(p->space);
    if (std::holds_alternative<ir::SelectorType>(type->body)) return 2;
    if (const auto* r = std::get_if<ir::RecordType>(&type->body)) return static_cast<std::size_t>(r->size);
    if (const auto* a = std::get_if<ir::ArrayType>(&type->body)) return a->count ? static_cast<std::size_t>(*a->count) * bytes_of(a->elem) : 0;
    if (const auto* c = std::get_if<ir::ClassType>(&type->body)) {
        // (bytes the decompiler knows no type of: `xunknown2`, `undefined4`, `unkbyte3` ...)
        for (const std::string_view kind : {"xunknown", "undefined", "unkbyte", "unkint", "unkuint", "unkfloat"}) {
            if (!c->name.starts_with(kind)) continue;
            std::size_t bytes = 0;
            const char* end = c->name.data() + c->name.size();
            const auto [at, error] = std::from_chars(c->name.data() + kind.size(), end, bytes);
            if (error == std::errc() && at == end) return bytes;
        }
    }
    return 0;
}

MemoryFacts memory_facts(const ir::Node* root) {
    Walk walk;
    walk.visit(root, false, false);
    return std::move(walk.facts);
}

}  // namespace cb::translate::l2
