// java/cpp03/cpp03_call.cpp -- the C++03 back end's calls: the program's own methods, the runtime's, java.lang.Object's, varargs
// (see cpp03.hpp).

#include <format>

#include "core/text.hpp"
#include "java/emit/ownership.hpp"
#include "java/cpp03/cpp03_internal.hpp"

namespace cb::java::cpp03 {

namespace ownership = cb::java::emit::ownership;
namespace typemap = cb::java::typemap;
using detail::class_type;

namespace {

// Whether the runtime prelude's `namespace holder { .. }` (JavaRT.h: Arrays, String, Integer ..) declares `name`. nullopt when
// the prelude holds no such namespace (or none is loaded): then nothing is known either way.
std::optional<bool> prelude_declares(std::string_view prelude, std::string_view holder, std::string_view name) {
    const std::string open = "\nnamespace " + std::string(holder) + " {";
    const std::size_t at = prelude.find(open);
    if (at == std::string_view::npos) return std::nullopt;
    const std::size_t end = prelude.find("\n}", at + open.size());
    const std::string_view block = prelude.substr(at, end == std::string_view::npos ? std::string_view::npos : end - at);
    const std::string call = std::string(name) + "(";
    for (std::size_t p = block.find(call); p != std::string_view::npos; p = block.find(call, p + 1))
        if (p > 0 && (block[p - 1] == ' ' || block[p - 1] == '\t' || block[p - 1] == '*' || block[p - 1] == '&')) return true;
    return false;
}

}  // namespace

Code Writer::write_call(const ir::Node& e, const ir::Call& c) {
    const ir::SymP& s = c.sym;
    if (!s || s->kind != ir::SymKind::Method)
        throw Decline("call " + (s ? std::string(ir::to_text(s->kind)) : std::string("unresolved")));
    const std::optional<std::string> owner_o = s->owner_simple();
    const std::string owner = owner_o ? *owner_o : "None";
    const std::vector<const ir::Node*> args = unmarked(c.args);   // the decompiler's EmptyN bridge arguments
    const bool target_value = c.target != nullptr && !ir::is<ir::TypeName>(c.target);
    if (typemap::boxed_value_types().contains(owner) && s->name.ends_with("Value") && s->params.empty() && target_value) {
        const Code recv = expr(c.target);   // Integer.intValue(): a boxed type is a primitive here, unless it is still in its JObject box
        if (!recv.ctype.starts_with("JObject")) {
            const std::string ct = ctype(e.type);
            return {"((" + ct + ")(" + recv.code + "))", ct};
        }
    }
    if (typemap::boxed_value_types().contains(owner) && s->name == "equals" && args.size() == 1 && target_value) {
        const Code recv = expr(c.target);   // Integer.equals(Integer): the primitives' values
        if (!recv.ctype.starts_with("JObject")) return {"(" + recv.code + " == " + expr(args[0]).code + ")", "bool"};
    }
    if (s->name == "ordinal" && s->params.empty() && c.target != nullptr) {
        const Code recv = expr(c.target);
        if (recv.ctype == "int") return {"(" + recv.code + ")", "int"};   // a constant-only enum is its ordinal
    }
    if (s->owner && *s->owner == "java.lang.Enum" && target_value) {   // java.lang.Enum's own, on a typed enum (a class here)
        const Code recv = expr(c.target);
        if (is_pointer(recv.ctype)) {
            const std::string via = checked(recv.code, recv.ctype) + "->";
            if ((s->name == "name" || s->name == "toString") && args.empty()) return {via + s->name + "()", "JavaString"};
            if (s->name == "ordinal" && args.empty()) return {via + "ordinal()", "int"};
            if (s->name == "compareTo" && args.size() == 1) return {via + "compareTo(" + expr(args[0]).code + ")", "int"};
        }
    }
    if (s->name == "valueOf" && args.size() == 1 && ir::is<ir::TypeName>(c.target) && r_.data().typed_enums.contains(owner))
        return {owner + "::valueOf(" + arg(args[0]) + ")", owner + "*"};   // the enum's own, by name
    if (s->owner && *s->owner == "java.lang.Object") return object_method(c);
    if (s->name == "values" && args.empty() && ir::is<ir::TypeName>(c.target) && r_.data().typed_enums.contains(owner))
        return {owner + "::values()", ctype(e.type)};   // the enum's own table
    std::string arg_text;
    if (s->varargs) {
        arg_text = varargs(c, args, owner);
    } else if (owner == "PrintStream" && (s->name == "print" || s->name == "println") && args.size() == 1) {
        arg_text = printable(args[0], true);   // println(point): the record's toString(), as Java prints it
    } else {
        std::vector<std::string> parts;
        for (const ir::Node* a : args) parts.push_back(arg(a));
        arg_text = detail::join_commas(parts);
    }
    const bool game = ctx_.is_game(s->owner);
    const jir::Method* parsed = game ? ctx_.parsed_method(owner, s->name, s->params) : nullptr;
    std::string ret_t;
    std::string method_name;
    if (game) {
        if (parsed == nullptr) throw Decline("method " + owner + "." + s->name + " not found");
        ret_t = ownership::return_cpp_type(*parsed, r_);
        method_name = r_.renamed_method(owner, s->name);
    } else if (local_classes_.contains(owner)) {   // a local class's own method, as the tree types it
        ret_t = ctype(s->ret, cb::java::types::Use::Return);
        method_name = name(s->name);
    } else if (typemap::functional_types().contains(owner)) {
        ret_t = ctype(e.type, cb::java::types::Use::Return);   // Function<int, int>::apply is int: the type argument, not Object
        method_name = name(s->name);
    } else {
        ret_t = library_return(owner, s->name, s->ret);
        method_name = name(s->name);   // File.delete() -> delete_(), as the runtime has it
    }
    const ir::Node* t = c.target;
    if (t == nullptr && s->is_static && game && lambda_depth_ > 0) return {owner + "::" + method_name + "(" + arg_text + ")", ret_t};
    if (t == nullptr) return {self_ + "->" + method_name + "(" + arg_text + ")", ret_t};
    if (ir::is<ir::TypeName>(t)) {
        if (!game) {
            if (s->owner && *s->owner == "java.lang.Math") {
                const auto it = detail::math_functions().find(s->name);
                if (it == detail::math_functions().end()) throw Decline("Math." + s->name);
                return {it->second + "(" + arg_text + ")", ctype(e.type)};
            }
            const ir::TypeP tt = detail::type_of(t);
            const std::string holder = (tt && tt->kind() == "class") ? tt->simple() : owner;
            if (!typemap::runtime_headers().contains(holder) && !typemap::javart_statics().contains(holder))
                throw Decline("library static call " + holder + "." + s->name);
            // a static the prelude's own namespace for the class does not have (String.join, before the runtime had it) would not
            // compile: declined, as a class the runtime lacks is
            if (typemap::javart_statics().contains(holder))
                if (const auto declared = prelude_declares(ctx_.runtime_header("JavaRT"), holder, method_name); declared && !*declared)
                    throw Decline("library static call " + holder + "." + s->name + " (the runtime has none)");
            return {holder + "::" + method_name + "(" + arg_text + ")", ret_t};   // as written: ARBVertexBufferObject::
        }
        return {owner + "::" + method_name + "(" + arg_text + ")", ret_t};
    }
    if (ir::is<ir::Super>(t)) {
        if (!parent_ || parent_->empty()) throw Decline("super call without a parent");
        const std::string via = self_ == "this" ? "" : self_ + "->";   // in a lambda: the enclosing object's
        return {via + *parent_ + "::" + method_name + "(" + arg_text + ")", ret_t};
    }
    if (ir::is<ir::This>(t)) return {expr(t).code + "->" + method_name + "(" + arg_text + ")", ret_t};   // Outer.this: its cbj_outer
    Code recv = expr(t);
    if (recv.ctype == "const char*") {
        recv.code = "JavaString(" + recv.code + ")";
        recv.ctype = "JavaString";
    }
    if (recv.code.starts_with("new ")) recv.code = "(" + recv.code + ")";   // new File(p).toURI(): `new` binds looser than ->
    return {checked(recv.code, recv.ctype) + (is_pointer(recv.ctype) ? "->" : ".") + method_name + "(" + arg_text + ")", ret_t};
}

Code Writer::object_method(const ir::Call& c) {
    const ir::Sym& s = *c.sym;
    const ir::Node* t = c.target;
    Code recv;
    if (t == nullptr || ir::is<ir::This>(t)) recv = {self_, cname_ + "*"};
    else recv = expr(t);
    const std::vector<const ir::Node*> args = unmarked(c.args);
    if (s.name == "getClass" && args.empty()) {
        if (recv.ctype.starts_with("JObject")) {   // a box: the class of the object it holds
            const char* access = is_pointer(recv.ctype) ? "->" : ".";
            return {std::format("(({}){}ti ? cbjClassOf(*({}){}ti) : (Class*)NULL)", recv.code, access, recv.code, access), "Class*"};
        }
        if (!is_pointer(recv.ctype)) throw Decline("getClass on " + recv.ctype);
        return {"cbjClassOf(typeid(*" + checked(recv.code, recv.ctype) + "))", "Class*"};
    }
    if (s.name == "equals" && args.size() == 1 && is_pointer(recv.ctype)) {
        const Code other = expr(args[0]);   // Object.equals is identity
        if ((is_pointer(other.ctype) && other.ctype == recv.ctype) || other.code == "NULL")
            return {"(" + recv.code + " == " + other.code + ")", "bool"};
        return {std::format("cbjIdentEq({}, {})", recv.code, other.code), "bool"};
    }
    if (s.name == "equals" && args.size() == 1 && recv.ctype.starts_with("JObject") && !is_pointer(recv.ctype))
        return {"(" + recv.code + ").equals(" + expr(args[0]).code + ")", "bool"};   // the box's own equals
    if (s.name == "toString" && args.empty() && is_pointer(recv.ctype)) return {checked(recv.code, recv.ctype) + "->toString()", "JavaString"};
    throw Decline("Object method " + s.name);
}

namespace {
namespace call_impl {

// The trailing arguments packed into the array a varargs method takes: `fixed` leading ones as they are, the rest as `elem[]`.
std::string pack_varargs(std::vector<std::string> codes, std::size_t fixed, const std::string& elem) {
    std::vector<std::string> rest;
    if (fixed < codes.size()) rest.assign(codes.begin() + static_cast<std::ptrdiff_t>(fixed), codes.end());
    codes.resize(std::min(fixed, codes.size()));
    codes.push_back(!rest.empty() ? std::format("(JArrayInit<{} >(), {})", elem, detail::join_commas(rest)) : std::format("JArray<{} >()", elem));
    return detail::join_commas(codes);
}

}  // namespace call_impl
}  // namespace

std::string Writer::varargs(const ir::Call& c, std::span<const ir::Node* const> args, std::string_view owner) {
    const ir::Sym& s = *c.sym;
    if (!ctx_.is_game(s.owner)) return library_varargs(c, args);
    const jir::Method* parsed = ctx_.parsed_method(owner, s.name, s.params);
    if (parsed == nullptr) throw Decline("method " + std::string(owner) + "." + s.name + " not found");
    const auto declared = split_params(ownership::params_str(*parsed, r_));
    if (declared.empty()) throw Decline("varargs method without parameters");
    std::vector<std::string> codes;
    for (const ir::Node* a : args) codes.push_back(arg(a));
    if (args.size() == s.params.size()) {
        const ir::TypeP lt = detail::type_of(args.back());
        if (lt && (lt->kind() == "array" || lt->kind() == "null")) return detail::join_commas(codes);   // the array itself was passed
    }
    std::string last = text::replace_all(declared.back().first, "const ", "");
    while (last.ends_with('&')) last.pop_back();
    return call_impl::pack_varargs(std::move(codes), s.params.size() - 1, array_element(text::trim(last)));
}

std::string Writer::library_varargs(const ir::Call& c, std::span<const ir::Node* const> args) {
    const ir::Sym& s = *c.sym;
    const ir::TypeP last = s.params.empty() ? ir::TypeP() : s.params.back();
    if (!last || last->kind() != "array")
        throw Decline("library varargs " + s.owner_simple().value_or("None") + "." + s.name);
    const std::string elem = array_element(ctype(last));
    std::vector<std::string> codes;
    for (const ir::Node* a : args) codes.push_back(arg(a));
    if (args.size() == s.params.size()) {
        const ir::TypeP lt = detail::type_of(args.back());
        if (lt && (lt->kind() == "array" || lt->kind() == "null")) return detail::join_commas(codes);
    }
    return call_impl::pack_varargs(std::move(codes), s.params.size() - 1, elem);
}

std::string Writer::library_field(std::string_view owner, std::string_view name, const ir::TypeP& type) const {
    if (owner == "System" && (name == "out" || name == "err")) return "System::_PrintStream";   // a value in the runtime (JavaRT.h)
    return ctype(type);
}

std::string Writer::library_return(std::string_view owner, std::string_view name, const ir::TypeP& ret_type) const {
    std::string base = r_.base_cpp(owner);
    base.erase(std::min(base.size(), base.find('<')));
    // an NIO buffer's position(int) / limit(int) answers the buffer (Java's return type says which overload): the runtime header's
    // first declaration is the getter's int, and `b.position(0).limit(n)` came out as a call on an int
    if ((name == "position" || name == "limit") && class_type(ret_type) != nullptr && ret_type->simple().ends_with("Buffer") && owner.ends_with("Buffer"))
        return std::string(owner) + "&";
    if (const auto declared = ctx_.runtime_return(owner, name); declared && !declared->empty()) return *declared;   // what the runtime's own header declares, first
    const auto& stubs = ctx_.runtime.stub_members();
    const std::map<std::string, cb::java::runtime::StubMembers, std::less<>>::const_iterator end = stubs.end();
    auto record = stubs.find(base);
    if (record == end) record = stubs.find(owner);
    std::set<std::string, std::less<>> seen;
    while (record != end && seen.insert(record->first).second) {
        const auto method = record->second.methods.find(name);
        if (method != record->second.methods.end() && !method->second.empty()) return method->second == "std::string" ? "JavaString" : method->second;
        record = record->second.parent ? stubs.find(*record->second.parent) : end;
    }
    if (name == "iterator") return "Iterator*";
    if (class_type(ret_type) != nullptr && ret_type->simple() == owner && owner.ends_with("Buffer"))
        return std::string(owner) + "&";   // NIO buffers chain by reference (put().put())
    if (!ret_type || ret_type->kind() == "void") return "void";
    return ctype(ret_type, cb::java::types::Use::Return);
}

}  // namespace cb::java::cpp03
