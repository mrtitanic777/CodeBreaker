#include "build/codegen16/arriving.hpp"

#include <algorithm>

namespace cb::build::codegen16 {
namespace {

class Reader {
public:
    explicit Reader(const Function& f) : f_(f) { found_.of.resize(f.locals.size()); }

    ArrivingUses run() {
        for (const Step& s : f_.body) {
            if (s.kind == Step::Kind::Branch || s.kind == Step::Kind::Switch) found_.has_ways = true;
            if (!s.value) continue;
            if (s.kind == Step::Kind::Return) {
                if (Arriving* v = word_variable(*s.value)) v->is_returned = true;
                if (without_widening(*s.value).op == Op::Call) found_.returns_call = true;
            }
            if (s.kind == Step::Kind::Branch) asked(*s.value);
            read(*s.value);
        }
        return std::move(found_);
    }

private:
    static const Node& without_widening(const Node& e) {
        const Node* x = &e;
        while (x->op == Op::Cast && size_of(x->type) >= size_of(x->a->type)) x = x->a;
        return *x;
    }
    Arriving* variable(const Node& e) {
        if (e.op != Op::Load || e.a->op != Op::LocalAddress || f_.locals[static_cast<std::size_t>(e.a->local)].passed < 0) return nullptr;
        return &found_.of[static_cast<std::size_t>(e.a->local)];
    }
    Arriving* word_variable(const Node& e) {
        const Node& x = without_widening(e);
        return size_of(x.type) == 2 ? variable(x) : nullptr;
    }
    // `(char)v` of a word, or a byte that is passed.
    Arriving* byte_of_variable(const Node& e) {
        const Node& x = without_widening(e);
        if (x.op == Op::Cast && size_of(x.type) == 1) return word_variable(*x.a);
        return size_of(x.type) == 1 ? variable(x) : nullptr;
    }
    bool is_byte_in_memory(const Node& e) {
        const Node& x = without_widening(e);
        return x.op == Op::Load && size_of(x.type) == 1 && !variable(x);
    }
    void asked(const Node& e) {
        if (Arriving* v = word_variable(e)) v->with_number = true;
    }
    void read(const Node& e) {
        if (e.op == Op::Compare) {
            for (const auto& [one, other] : {std::pair{e.a, e.b}, std::pair{e.b, e.a}}) {
                if (Arriving* v = byte_of_variable(*one); v && is_byte_in_memory(*other)) v->meets_byte = v->beside_byte = true;
                if (other->op == Op::Constant) asked(*one);
            }
        }
        if (e.op == Op::Call) found_.calls = true;
        if (e.op == Op::Not) asked(*e.a);
        if (e.op == Op::Assign && size_of(e.type) == 1) {
            if (Arriving* v = byte_of_variable(*e.b)) v->meets_byte = true;
        }
        if (e.op == Op::Cast && size_of(e.type) == 1) {
            if (Arriving* v = word_variable(*e.a)) v->has_bytes_read = true;
        }
        for (const Node* k : {e.a, e.b, e.c})
            if (k) read(*k);
        for (const Node* k : e.arguments) read(*k);
    }

    const Function& f_;
    ArrivingUses found_;
};

}  // namespace

ArrivingUses uses_of_arriving(const Function& function) { return Reader(function).run(); }

}  // namespace cb::build::codegen16
