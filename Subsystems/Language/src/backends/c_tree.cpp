// translate/backends/c_tree.cpp -- see c_tree.hpp.

#include "translate/backends/c_tree.hpp"

#include <cstdint>
#include <map>
#include <variant>

namespace cb::translate::backends::c_tree {

const ir::PtrType* as_ptr(const ir::TypeP& type) { return type ? std::get_if<ir::PtrType>(&type->body) : nullptr; }
const ir::ArrayType* as_array(const ir::TypeP& type) { return type ? std::get_if<ir::ArrayType>(&type->body) : nullptr; }
const ir::PrimType* as_prim(const ir::TypeP& type) { return type ? std::get_if<ir::PrimType>(&type->body) : nullptr; }
bool is_ptr(const ir::TypeP& type) { return as_ptr(type) != nullptr; }
bool is_array(const ir::TypeP& type) { return as_array(type) != nullptr; }
bool is_bool(const ir::TypeP& type) {
    const ir::PrimType* p = as_prim(type);
    return p != nullptr && p->prim == ir::Prim::Bool;
}
bool is_float(const ir::TypeP& type) {
    const ir::PrimType* p = as_prim(type);
    return p != nullptr && (p->prim == ir::Prim::F32 || p->prim == ir::Prim::F64 || p->prim == ir::Prim::F80);
}
bool is_integer(const ir::TypeP& type) { return as_prim(type) != nullptr && !is_bool(type) && !is_float(type); }
bool is_signed(const ir::TypeP& type, bool char_signed) {
    const ir::PrimType* p = as_prim(type);
    if (p == nullptr) return false;
    switch (p->prim) {
        case ir::Prim::I8: case ir::Prim::I16: case ir::Prim::I32: case ir::Prim::I64: return true;
        case ir::Prim::Char: return p->is_signed.value_or(char_signed);
        default: return false;
    }
}
unsigned bits_of(const ir::TypeP& type) {
    const ir::PrimType* p = as_prim(type);
    if (p == nullptr) return 0;
    switch (p->prim) {
        case ir::Prim::Bool: case ir::Prim::I8: case ir::Prim::U8: case ir::Prim::Char: return 8;
        case ir::Prim::I16: case ir::Prim::U16: return 16;
        case ir::Prim::I32: case ir::Prim::U32: case ir::Prim::F32: return 32;
        default: return 64;
    }
}
bool is_null(const ir::Node* node) {
    bool pointer = false;   // (an integer 0 is NULL once something makes it a pointer)
    for (;;) {
        node = strip_paren(node);
        if (node == nullptr) return false;
        if (node->type && (is_ptr(node->type) || std::holds_alternative<ir::NullType>(node->type->body))) pointer = true;
        const auto* c = ir::get<ir::Cast>(node);
        if (c == nullptr) break;
        node = c->x;
    }
    const auto* lit = ir::get<ir::Lit>(node);
    if (lit == nullptr) return false;
    if (std::holds_alternative<std::monostate>(lit->value)) return true;
    const auto* i = std::get_if<std::int64_t>(&lit->value);
    return i != nullptr && *i == 0 && pointer;
}

Lib lib_of(std::string_view n) {
    static const std::map<std::string_view, Lib, std::less<>> table = {
        {"printf", Lib::Printf}, {"puts", Lib::Puts}, {"putchar", Lib::Putchar}, {"malloc", Lib::Malloc}, {"calloc", Lib::Calloc}, {"free", Lib::Free},
        {"strlen", Lib::Strlen}, {"strcmp", Lib::Strcmp}, {"strcpy", Lib::Strcpy}, {"memset", Lib::Memset}, {"memcpy", Lib::Memcpy}, {"abs", Lib::Abs},
        {"labs", Lib::Abs}, {"sqrt", Lib::Math1}, {"fabs", Lib::Math1}, {"floor", Lib::Math1}, {"ceil", Lib::Math1}, {"sin", Lib::Math1}, {"cos", Lib::Math1},
        {"tan", Lib::Math1}, {"exp", Lib::Math1}, {"log", Lib::Math1}, {"log10", Lib::Math1}, {"pow", Lib::Math2}, {"fmod", Lib::Math2}, {"exit", Lib::Exit},
        {"atoi", Lib::Atoi}};
    const auto it = table.find(n);
    return it == table.end() ? Lib::None : it->second;
}

}  // namespace cb::translate::backends::c_tree
