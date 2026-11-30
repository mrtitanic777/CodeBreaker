// translate/backends/rust_c_program.cpp -- reading the tree, the types, and the program of the Rust back end's C rule set (see rust_c.hpp).

#include "java/paths.hpp"
#include "translate/backends/rust_c_internal.hpp"

namespace cb::translate::backends::rust_c {

std::filesystem::path default_runtime_dir() { return java::JavaData::locate().root().parent_path() / "translate" / "runtime" / "rust_c"; }

std::string program(Arena& arena, std::span<ir::Node* const> units, const std::string& main) {
    detail::Program prog(arena, units, main);
    return prog.write();
}

rust_emit::Package package(Arena& arena, std::span<ir::Node* const> units, const std::string& main, const std::filesystem::path& runtime_dir) {
    return {program(arena, units, main), runtime_dir.empty() ? default_runtime_dir() : runtime_dir, "crt.rs"};
}

}  // namespace cb::translate::backends::rust_c

namespace cb::translate::backends::rust_c::detail {

// ---- reading the tree ------------------------------------------------------------------------------------------------------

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
const ir::Node* strip_paren(const ir::Node* node) {
    while (const auto* p = ir::get<ir::Paren>(node)) node = p->x;
    return node;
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
}

void Program::read_units() {
    for (const ir::Node* node : units_) {
        const auto* unit = ir::get<ir::Unit>(node);
        if (unit == nullptr) throw Decline("a program whose units are not Unit nodes");
        if (unit->target && unit->target->char_signed) char_signed_ = *unit->target->char_signed;
        for (const ir::Node* member : unit->types) {
            if (const auto* cd = ir::get<ir::ClassDecl>(member)) {
                const std::string kind = cd->kind.value_or("struct");
                if (kind != "struct" && kind != "union") throw Decline("a " + kind + " (" + cd->name.value_or("?") + ") in a C program");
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
            } else if (const auto* u = ir::get<ir::Unsupported>(member)) {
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
    return rust_emit::member_ident(name);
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
    static const std::set<std::string_view> prelude = {"Option", "Some", "None", "Vec", "String", "Box", "Result", "Ok", "Err", "Self", "Copy", "Clone", "Arg"};
    std::string n = rust_emit::member_ident(cd->name.value_or("record"));
    if (prelude.contains(n) || by_name_.contains(n)) n += "_s";   // a Rust word, or a function's name (C keeps tags apart; Rust does not)
    return n;
}

std::string Program::rtype(const ir::TypeP& type) const {
    if (!type) throw Decline("a value of no type");
    if (const auto* prim = as_prim(type)) {
        switch (prim->prim) {
            case ir::Prim::Bool: return "bool";
            case ir::Prim::I8: return "i8";
            case ir::Prim::U8: return "u8";
            case ir::Prim::I16: return "i16";
            case ir::Prim::U16: return "u16";
            case ir::Prim::I32: return "i32";
            case ir::Prim::U32: return "u32";
            case ir::Prim::I64: return "i64";
            case ir::Prim::U64: return "u64";
            case ir::Prim::F32: return "f32";
            case ir::Prim::F64: return "f64";
            case ir::Prim::Char: return prim->is_signed.value_or(char_signed_) ? "i8" : "u8";
            case ir::Prim::F80: throw Decline("long double: Rust has no extended floating point");
        }
    }
    if (std::holds_alternative<ir::ClassType>(type->body)) return record_name(type);
    if (const auto* a = as_array(type)) {
        if (!a->count) throw Decline("an array of unknown size");
        if (a->rank != 1) throw Decline("a multi-dimensional array object");
        return "[" + rtype(a->elem) + "; " + std::to_string(*a->count) + "]";
    }
    if (const auto* ptr = as_ptr(type)) {
        if (ptr->ref) throw Decline("a C++ reference");
        if (ptr->space != ir::AddressSpace::Flat) throw Decline("a pointer that is not flat");
        if (std::holds_alternative<ir::VoidType>(ptr->to->body)) return "*mut u8";
        if (std::holds_alternative<ir::FnType>(ptr->to->body)) throw Decline("a pointer to a function type");
        return "*mut " + rtype(ptr->to);
    }
    if (const auto* fp = std::get_if<ir::FnPtrType>(&type->body)) {
        const auto* fn = fp->fn ? std::get_if<ir::FnType>(&fp->fn->body) : nullptr;
        if (fn == nullptr) throw Decline("a function pointer whose type is not known");
        if (fn->variadic) throw Decline("a pointer to a variadic function");
        std::vector<std::string> params;
        for (const ir::FnParam& prm : fn->params) params.push_back(rtype(prm.type));
        std::string out = "unsafe fn(" + rust_emit::join(params) + ")";
        if (fn->result.type && !std::holds_alternative<ir::VoidType>(fn->result.type->body)) out += " -> " + rtype(fn->result.type);
        return out;
    }
    if (std::holds_alternative<ir::VoidType>(type->body)) return "()";
    throw Decline("the type " + ir::to_text(*type) + " has no Rust form");
}

std::string Program::write() {
    const ir::MethodDecl* entry = function(main_name_.empty() ? "main" : main_name_);
    if (entry == nullptr || !ir::present(entry->body)) throw Decline("a program with no main function");
    if (!entry->params.empty()) throw Decline("main with parameters (argc and argv are not modelled)");

    Lines body;
    for (const ir::ClassDecl* cd : records_) {
        const bool is_union = cd->kind.value_or("struct") == "union";
        body.push_back("#[repr(C)]");
        body.push_back("#[derive(Clone, Copy)]");
        body.push_back(std::string(is_union ? "union " : "struct ") + record_name(ir::class_type(cd->qname.value_or(cd->name.value_or("")))) + " {");
        for (const ir::Node* m : cd->members) {
            const auto* f = ir::get<ir::FieldDecl>(m);
            if (f == nullptr) throw Decline("a member of " + cd->name.value_or("?") + " that is not a field");
            if (has_mod(f->mods, "bitfield")) throw Decline("a bit-field (" + f->sym->name + ")");
            if (has_mod(f->mods, "static")) throw Decline("a static member of a struct");
            body.push_back("    " + rust_emit::member_ident(f->sym->name) + ": " + rtype(f->type ? f->type : f->sym->type) + ",");
        }
        body.push_back("}");
        body.push_back("");
    }
    for (const ir::FieldDecl* f : globals_) {
        const ir::TypeP type = f->type ? f->type : f->sym->type;
        const std::string name = rust_emit::member_ident(f->sym->name);
        if (has_mod(f->mods, "extern") && f->init == nullptr) throw Decline("an external variable (" + f->sym->name + ")");
        std::string init;
        if (f->init != nullptr) {
            Writer w(*this, nullptr);
            init = w.global_value(f->init, type).text;
        } else {
            init = "unsafe { std::mem::zeroed() }";
        }
        const bool constant = has_mod(f->mods, "const") && f->init != nullptr && !is_array(type) && !std::holds_alternative<ir::ClassType>(type->body) && !is_ptr(type);
        body.push_back(std::string(constant ? "const " : "static mut ") + name + ": " + rtype(type) + " = " + init + ";");
    }
    if (!globals_.empty()) body.push_back("");
    Lines funcs;
    for (const ir::MethodDecl* fn : functions_) {
        Writer w(*this, fn);
        for (std::string& line : w.function()) funcs.push_back(std::move(line));
        funcs.push_back("");
    }
    for (const std::string& h : hoisted_) body.push_back(h);

    Lines out;
    out.push_back("#![allow(dead_code, non_camel_case_types, non_snake_case, non_upper_case_globals, unused_assignments, unused_mut, unused_variables, unused_parens, unused_comparisons, unreachable_code)]");
    out.push_back("");
    out.push_back("#[path = \"runtime/crt.rs\"]");
    out.push_back("mod crt;");
    out.push_back("");
    for (std::string& line : body) out.push_back(std::move(line));
    for (std::string& line : funcs) out.push_back(std::move(line));
    const bool returns_value = entry->ret && !std::holds_alternative<ir::VoidType>(entry->ret->body);
    out.push_back("fn main() {");
    const std::string call = function_name(entry->name.value_or("main")) + "()";
    if (returns_value) {
        out.push_back("    let code = unsafe { " + call + " };");
        out.push_back("    crt::exit(code as i32);");
    } else {
        out.push_back("    unsafe { " + call + " };");
        out.push_back("    crt::exit(0);");
    }
    out.push_back("}");
    std::string text;
    for (const std::string& line : out) text += line + "\n";
    return text;
}

}  // namespace cb::translate::backends::rust_c::detail
