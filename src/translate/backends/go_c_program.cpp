// translate/backends/go_c_program.cpp -- reading the tree, the types, and the program of the Go back end's C rule set: what a struct, a global and a function
// become (see go_c.hpp for the model).

#include <algorithm>

#include "java/paths.hpp"
#include "translate/backends/go_c_internal.hpp"

namespace cb::translate::backends::go_c {

std::filesystem::path default_runtime_dir() { return java::JavaData::locate().root().parent_path() / "translate" / "runtime" / "go_c"; }

std::string program(Arena& arena, std::span<ir::Node* const> units, const std::string& main) {
    detail::Program prog(arena, units, main);
    return prog.write();
}

go_emit::Package package(Arena& arena, std::span<ir::Node* const> units, const std::string& main, const std::filesystem::path& runtime_dir) {
    return {"cprog", program(arena, units, main), "crt", runtime_dir.empty() ? default_runtime_dir() : runtime_dir};
}

}  // namespace cb::translate::backends::go_c

namespace cb::translate::backends::go_c::detail {

// ---- reading the tree ------------------------------------------------------------------------------------------------------

const ir::PtrType* as_ptr(const ir::TypeP& type) { return type ? std::get_if<ir::PtrType>(&type->body) : nullptr; }
const ir::ArrayType* as_array(const ir::TypeP& type) { return type ? std::get_if<ir::ArrayType>(&type->body) : nullptr; }
const ir::PrimType* as_prim(const ir::TypeP& type) { return type ? std::get_if<ir::PrimType>(&type->body) : nullptr; }
bool is_ptr(const ir::TypeP& type) { return as_ptr(type) != nullptr; }
bool is_array(const ir::TypeP& type) { return as_array(type) != nullptr; }

bool is_integer(const ir::TypeP& type, bool) {
    const ir::PrimType* p = as_prim(type);
    return p != nullptr && p->prim != ir::Prim::Bool && p->prim != ir::Prim::F32 && p->prim != ir::Prim::F64 && p->prim != ir::Prim::F80;
}
bool is_float(const ir::TypeP& type) {
    const ir::PrimType* p = as_prim(type);
    return p != nullptr && (p->prim == ir::Prim::F32 || p->prim == ir::Prim::F64 || p->prim == ir::Prim::F80);
}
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

const ir::Node* strip_paren(const ir::Node* node) {
    while (const auto* p = ir::get<ir::Paren>(node)) node = p->x;
    return node;
}
const ir::Node* strip(const ir::Node* node) {
    for (;;) {
        node = strip_paren(node);
        const auto* c = ir::get<ir::Cast>(node);
        if (c == nullptr || !c->implicit) return node;
        node = c->x;
    }
}
bool has_mod(const std::vector<std::string>& mods, std::string_view mod) {
    for (const std::string& m : mods)
        if (m == mod) return true;
    return false;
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

// ---- the program -----------------------------------------------------------------------------------------------------------

Program::Program(Arena& arena, std::span<ir::Node* const> units, std::string main) : arena_(arena), units_(units.begin(), units.end()), main_name_(std::move(main)) {
    read_units();
    forms_.read(functions_, by_name_, char_signed_);
}

void Program::read_units() {
    for (const ir::Node* node : units_) {
        const auto* unit = ir::get<ir::Unit>(node);
        if (unit == nullptr) throw Decline("a program whose units are not Unit nodes");
        if (unit->target && unit->target->char_signed) char_signed_ = *unit->target->char_signed;
        for (const ir::Node* member : unit->types) {
            if (const auto* cd = ir::get<ir::ClassDecl>(member)) {
                const std::string kind = cd->kind.value_or("struct");
                if (kind == "union") throw Decline("a union (" + cd->name.value_or("?") + "): Go has no unions, and a byte-array model of one is not written");
                if (kind != "struct") throw Decline("a " + kind + " (" + cd->name.value_or("?") + ") in a C program");
                if (!cd->members.empty() || cd->layout) {
                    records_.push_back(cd);
                    record_by_qname_[cd->qname.value_or(cd->name.value_or(""))] = cd;
                }
            } else if (const auto* f = ir::get<ir::FieldDecl>(member)) {
                globals_.push_back(f);
            } else if (const auto* m = ir::get<ir::MethodDecl>(member)) {
                const std::string name = m->name.value_or(m->sym ? m->sym->name : "");
                if (m->kind.value_or("function") != "function") throw Decline("a member function (" + name + ") in a C program");
                if (!ir::present(m->body)) {
                    if (!by_name_.contains(name)) by_name_[name] = m;
                    continue;
                }
                by_name_[name] = m;
                functions_.push_back(m);
            } else if (ir::is<ir::Unsupported>(member)) {
                const auto* u = ir::get<ir::Unsupported>(member);
                throw Decline("a construct the front end did not read: " + u->kind.value_or("?") + (u->raw ? " (" + *u->raw + ")" : ""));
            } else if (!ir::is<ir::Empty>(member) && !ir::is<ir::Comment>(member)) {
                throw Decline(std::string("a ") + std::string(ir::kind_name(*member)) + " at the top of a C program");
            }
        }
    }
    for (ir::Node* unit : units_) {
        for (const ir::Node* node : ir::walk(unit)) {
            if (const auto* u = ir::get<ir::Unsupported>(node)) throw Decline("a construct the front end did not read: " + u->kind.value_or("?") + (u->raw ? " (" + *u->raw + ")" : ""));
        }
    }
}

const ir::MethodDecl* Program::function(std::string_view name) const {
    const auto it = by_name_.find(std::string(name));
    return it == by_name_.end() ? nullptr : it->second;
}

std::string Program::function_name(std::string_view name) const {
    if (name == "main") return "main_";
    return go_emit::ident(name);
}

const ir::ClassDecl* Program::record(const ir::TypeP& type) const {
    const auto* c = type ? std::get_if<ir::ClassType>(&type->body) : nullptr;
    if (c == nullptr) return nullptr;
    const auto it = record_by_qname_.find(c->name);
    return it == record_by_qname_.end() ? nullptr : it->second;
}

std::string Program::record_name(const ir::TypeP& type) const {
    const ir::ClassDecl* cd = record(type);
    if (cd == nullptr) {
        const auto* c = type ? std::get_if<ir::ClassType>(&type->body) : nullptr;
        throw Decline("the type " + (c != nullptr ? c->name : ir::to_text(*type)) + " has no definition in the program");
    }
    std::string n = go_emit::type_name(cd->name.value_or("record"));
    if (go_emit::ident(n) != n || by_name_.contains(n)) n += "_s";   // a Go word, or a function's name (C keeps tags apart; Go does not)
    return n;
}

std::string Program::gtype(const ir::TypeP& type, Cls cls) const {
    if (!type) throw Decline("a value of no type");
    if (const auto* prim = as_prim(type)) {
        switch (prim->prim) {
            case ir::Prim::Bool: return "bool";
            case ir::Prim::I8: return "int8";
            case ir::Prim::U8: return "uint8";
            case ir::Prim::I16: return "int16";
            case ir::Prim::U16: return "uint16";
            case ir::Prim::I32: return "int32";
            case ir::Prim::U32: return "uint32";
            case ir::Prim::I64: return "int64";
            case ir::Prim::U64: return "uint64";
            case ir::Prim::F32: return "float32";
            case ir::Prim::F64: return "float64";
            case ir::Prim::Char: return prim->is_signed.value_or(char_signed_) ? "int8" : "uint8";
            case ir::Prim::F80: throw Decline("long double: Go has no extended floating point");
        }
    }
    if (std::holds_alternative<ir::ClassType>(type->body)) return record_name(type);
    if (const auto* a = as_array(type)) {
        if (!a->count) throw Decline("an array of unknown size");
        if (a->rank != 1) throw Decline("a multi-dimensional array object");
        return "[" + std::to_string(*a->count) + "]" + gtype(a->elem, cls);
    }
    if (const auto* ptr = as_ptr(type)) {
        if (ptr->ref) throw Decline("a C++ reference");
        if (ptr->space != ir::AddressSpace::Flat) throw Decline("a pointer that is not flat");
        if (std::holds_alternative<ir::VoidType>(ptr->to->body)) throw Decline("a void pointer (only malloc's result is cast from one)");
        if (is_ptr(ptr->to)) throw Decline("a pointer to a pointer");
        if (std::holds_alternative<ir::FnType>(ptr->to->body)) throw Decline("a pointer to a function type");
        return (cls == Cls::Span ? "[]" : "*") + gtype(ptr->to, Cls::Object);
    }
    if (const auto* fp = std::get_if<ir::FnPtrType>(&type->body)) {
        const auto* fn = fp->fn ? std::get_if<ir::FnType>(&fp->fn->body) : nullptr;
        if (fn == nullptr) throw Decline("a function pointer whose type is not known");
        if (fn->variadic) throw Decline("a pointer to a variadic function");
        std::vector<std::string> params;
        for (const ir::FnParam& prm : fn->params) {
            if (is_ptr(prm.type) || is_array(prm.type)) throw Decline("a pointer passed through a function pointer");
            params.push_back(gtype(prm.type));
        }
        std::string out = "func(" + go_emit::join(params) + ")";
        if (fn->result.type && !std::holds_alternative<ir::VoidType>(fn->result.type->body)) {
            if (is_ptr(fn->result.type)) throw Decline("a pointer returned through a function pointer");
            out += " " + gtype(fn->result.type);
        }
        return out;
    }
    if (std::holds_alternative<ir::VoidType>(type->body)) throw Decline("a value of type void");
    throw Decline("the type " + ir::to_text(*type) + " has no Go form");
}

Lines Program::record_text(const ir::ClassDecl& cd) const {
    Lines out;
    const std::string owner = cd.qname.value_or(cd.name.value_or(""));
    out.push_back("type " + record_name(ir::class_type(owner)) + " struct {");
    for (const ir::Node* m : cd.members) {
        const auto* f = ir::get<ir::FieldDecl>(m);
        if (f == nullptr) throw Decline("a member of struct " + cd.name.value_or("?") + " that is not a field");
        if (has_mod(f->mods, "bitfield")) throw Decline("a bit-field (" + f->sym->name + ")");
        if (has_mod(f->mods, "static")) throw Decline("a static member of a struct");
        out.push_back("\t" + go_emit::field_ident(f->sym->name) + " " + gtype(f->type ? f->type : f->sym->type, cls(field_key(owner, f->sym->name))));
    }
    out.push_back("}");
    return out;
}

Lines Program::global_text(const ir::FieldDecl& f) {
    const ir::TypeP type = f.type ? f.type : f.sym->type;
    const std::string name = go_emit::ident(f.sym->name);
    const Cls c = cls("G:" + f.sym->name);
    if (has_mod(f.mods, "extern") && f.init == nullptr) throw Decline("an external variable (" + f.sym->name + ")");
    if (f.init == nullptr) return {"var " + name + " " + gtype(type, c)};
    Writer w(*this, nullptr);
    const Code init = w.global_value(f.init, type, c);
    return {"var " + name + " " + gtype(type, c) + " = " + init.text};
}

Lines Program::function_text(const ir::MethodDecl& fn) {
    Writer w(*this, &fn);
    return w.function();
}

std::string Program::write() {
    // the C main runs first: the program needs one
    const ir::MethodDecl* entry = function(main_name_.empty() ? "main" : main_name_);
    if (entry == nullptr || !ir::present(entry->body)) throw Decline("a program with no main function");
    if (!entry->params.empty()) throw Decline("main with parameters (argc and argv are not modelled)");

    Lines body;
    for (const ir::ClassDecl* cd : records_) {
        for (std::string& line : record_text(*cd)) body.push_back(std::move(line));
        body.push_back("");
    }
    // enumeration constants and constants come first as Go constants, the other globals as variables
    for (const ir::FieldDecl* f : globals_) {
        for (std::string& line : global_text(*f)) body.push_back(std::move(line));
    }
    if (!globals_.empty()) body.push_back("");
    Lines funcs;
    for (const ir::MethodDecl* fn : functions_) {
        for (std::string& line : function_text(*fn)) funcs.push_back(std::move(line));
        funcs.push_back("");
    }
    for (const std::string& h : hoisted_) body.push_back(h);

    Lines out;
    out.push_back("package main");
    out.push_back("");
    out.push_back("import (");
    if (math_) out.push_back("\t\"math\"");
    out.push_back("");
    out.push_back("\t\"cprog/crt\"");
    out.push_back(")");
    out.push_back("");
    for (std::string& line : body) out.push_back(std::move(line));
    for (std::string& line : funcs) out.push_back(std::move(line));
    const bool returns_value = entry->ret && !std::holds_alternative<ir::VoidType>(entry->ret->body);
    out.push_back("func main() {");
    out.push_back("\tdefer crt.Flush()");
    out.push_back(returns_value ? "\tcrt.Exit(int(" + function_name(entry->name.value_or("main")) + "()))" : "\t" + function_name(entry->name.value_or("main")) + "()\n\tcrt.Exit(0)");
    out.push_back("}");
    std::string text;
    for (const std::string& line : out) text += line + "\n";
    return text;
}

}  // namespace cb::translate::backends::go_c::detail
