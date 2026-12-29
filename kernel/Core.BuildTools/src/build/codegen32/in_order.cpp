#include "build/codegen32/in_order.hpp"

#include <stdexcept>
#include <utility>

namespace cb::build::codegen32 {

namespace {

constexpr int kConversion = 0x34;

int digit_of(int number) {
    const int high = number >> 8;
    return (((high - number) >> 4) - high + number) & 15;
}

// The numbers the operators count with.
int number_of(const Node* n) {
    using codegen16::Relation;
    switch (n->op) {
    case Op::Add: return 2;
    case Op::Sub: return 3;
    case Op::Mul: return 4;
    case Op::Div: return 5;
    case Op::Mod: return 6;
    case Op::Shl: return 9;
    case Op::Shr: return 0xA;
    case Op::Negate: return 8;
    case Op::And: return 0xB;
    case Op::Or: return 0xC;
    case Op::Xor: return 0xD;
    case Op::Complement: return 0xE;
    case Op::Compare:
        switch (n->relation) {
        case Relation::Equal: return 0x1F;
        case Relation::NotEqual: return 0x20;
        case Relation::GreaterEqual: return 0x21;
        case Relation::Greater: return 0x22;
        case Relation::LessEqual: return 0x23;
        case Relation::Less: return 0x24;
        }
        return 0;
    default: return kConversion;
    }
}
int of_one(int op, int k) { return (((op >> 4) - op + k) & 15) | ((k + 0x20) & ~15); }
int of_two(int op, int a, int b) { return (((op >> 4) - op + a + b) & 15) | ((a + b + 0x20) & ~15); }

bool changes_places(Op op) { return op == Op::Mul || op == Op::And || op == Op::Or || op == Op::Xor; }

}  // namespace

int key_of(const Function& f, const Node* n) {
    if (n == nullptr) return 0;
    switch (n->op) {
    case Op::Constant: return digit_of(n->value);
    case Op::LocalAddress: return digit_of(f.locals[static_cast<std::size_t>(n->local)].declared + n->value) | 0x10;
    case Op::GlobalAddress: case Op::CodeAddress: return digit_of(f.declared[n->symbol - 1] + n->value) | 0x10;
    case Op::Load: {
        const int k = key_of(f, n->a);
        return ((k - 0x2D) & 15) | ((k + 0x10) & ~15);
    }
    case Op::Cast: {
        const int k = key_of(f, n->a);
        return codegen16::size_of(n->type) == codegen16::size_of(n->a->type) ? k : of_one(kConversion, k);
    }
    case Op::Negate: case Op::Complement: case Op::Not: return of_one(number_of(n), key_of(f, n->a));
    case Op::Call: {
        int k = 0x70 + key_of(f, n->a);
        for (const Node* a : n->arguments) k += key_of(f, a) & ~15;
        return k;
    }
    default: return of_two(number_of(n), key_of(f, n->a), key_of(f, n->b)) + (n->c != nullptr ? key_of(f, n->c) & ~15 : 0);
    }
}

int key_of_negated(int k) { return ((k + 8) & 15) | ((k + 0x20) & ~15); }

void put_in_order(const Function& f, Node* n) {
    if (n == nullptr) return;
    for (Node* a : n->arguments) put_in_order(f, a);
    put_in_order(f, n->c);
    if (changes_places(n->op)) {
        // a chain leans to the left: x op (y op z) is (x op y) op z
        while (n->b->op == n->op && n->b->type == n->type) {
            if (n->a->op == n->op && n->a->type == n->type) {
                Node* right = n->b;      // (w op x) op (y op z): z goes to the root, y joins the left side
                Node* z = right->b;
                right->b = right->a;
                right->a = n->a;
                n->a = right;
                n->b = z;
            } else std::swap(n->a, n->b);
        }
    }
    put_in_order(f, n->b);
    put_in_order(f, n->a);
    if (changes_places(n->op)) {
        if (n->a->op == n->op && n->a->type == n->type) {
            if (key_of(f, n->a->b) < key_of(f, n->b)) {
                std::swap(n->a->b, n->b);
                put_in_order(f, n->a);
            }
        } else if (key_of(f, n->a) < key_of(f, n->b)) std::swap(n->a, n->b);
    } else if (n->op == Op::Compare && key_of(f, n->a) < key_of(f, n->b)) {
        std::swap(n->a, n->b);
        n->relation = codegen16::swapped(n->relation);
    }
}

}  // namespace cb::build::codegen32
