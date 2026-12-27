#include <algorithm>
#include <cmath>
#include <functional>

#include "lower_internal.hpp"

namespace cb::translate::frontends::swift {

namespace {

constexpr std::int64_t kForever = 0x40000000;   // a count that never ends: an object the program was made with

ir::Prim c_prim(ty::Prim p) {
    switch (p) {
        case ty::Prim::I8: return ir::Prim::I8;
        case ty::Prim::I16: return ir::Prim::I16;
        case ty::Prim::I32: return ir::Prim::I32;
        case ty::Prim::I64: return ir::Prim::I64;
        case ty::Prim::U8: return ir::Prim::U8;
        case ty::Prim::U16: return ir::Prim::U16;
        case ty::Prim::U32: return ir::Prim::U32;
        case ty::Prim::U64: return ir::Prim::U64;
        case ty::Prim::F32: return ir::Prim::F32;
        case ty::Prim::F64: return ir::Prim::F64;
        default: return ir::Prim::Bool;
    }
}
std::string_view prim_word(ty::Prim p) {
    switch (p) {
        case ty::Prim::I8: return "i8";
        case ty::Prim::I16: return "i16";
        case ty::Prim::I32: return "i32";
        case ty::Prim::I64: return "i64";
        case ty::Prim::U8: return "u8";
        case ty::Prim::U16: return "u16";
        case ty::Prim::U32: return "u32";
        case ty::Prim::U64: return "u64";
        case ty::Prim::F32: return "f32";
        case ty::Prim::F64: return "f64";
        case ty::Prim::String: return "string";
        case ty::Prim::Character: return "character";
        default: return "bool";
    }
}

}  // namespace

std::string readable(std::string_view text) {
    std::string s;
    for (const char c : text) {
        if (std::isalnum(static_cast<unsigned char>(c))) s += c;
        else if (!s.empty() && s.back() != '_') s += '_';
        if (s.size() > 40) break;
    }
    while (s.ends_with('_')) s.pop_back();
    if (!s.empty() && std::isdigit(static_cast<unsigned char>(s[0]))) s = "p" + s;   // (`$0`)
    return s;
}

// ---- nodes

N Lower::deref(N p) {
    if (const auto* u = ir::get<ir::Unary>(p); u != nullptr && u->op == "&") return u->x;
    return unary("*", p, std::get<ir::PtrType>(p->type->body).to);
}
N Lower::address(N place) {
    if (const auto* u = ir::get<ir::Unary>(place); u != nullptr && u->op == "*") return u->x;
    return unary("&", place, ptr(place->type));
}
N Lower::call(const std::string& f, std::vector<N> args, ir::TypeP result) {
    return make(ir::Call{.sym = ir::make_sym(ir::SymKind::Function, f, std::nullopt, true, result), .args = std::move(args)}, result);
}
N Lower::call_pointer(N f, std::vector<N> args, ir::TypeP result) {
    ir::FnType t;
    for (const N a : args) t.params.push_back({.type = a->type});
    t.result.type = result;
    N pointer = cast(f, ir::make_type(ir::FnPtrType{.fn = ir::make_type(std::move(t))}));
    return make(ir::Call{.target = pointer, .args = std::move(args), .form = ir::CallForm::Indirect}, result);
}
void Lower::add_struct(const std::string& n, const char* kind, const std::vector<std::pair<std::string, ir::TypeP>>& fields) {
    std::vector<N> members;
    for (const auto& [f, t] : fields) members.push_back(make(ir::FieldDecl{.sym = ir::make_sym(ir::SymKind::Field, f, n, false, t), .type = t}));
    if (fields.empty()) members.push_back(make(ir::FieldDecl{.sym = ir::make_sym(ir::SymKind::Field, "nothing", n, false, int_()), .type = int_()}));
    structs.push_back(make(ir::ClassDecl{.name = n, .kind = kind, .members = std::move(members)}));
}
void Lower::add_variable(const std::string& n, ir::TypeP type, N init, bool constant) {
    std::vector<std::string> mods{"static"};
    if (constant) mods.push_back("const");
    variables.push_back(make(ir::FieldDecl{.sym = ir::make_sym(ir::SymKind::Global, n, std::nullopt, true, type), .type = type, .init = init, .mods = std::move(mods)}));
}

// ---- types

std::string Lower::key(ty::Type t) {
    switch (t->form) {
        case ty::TypeForm::Nominal: {
            std::string s = "n" + std::to_string(t->nominal->id);
            if (!t->args.empty()) {
                s += "<";
                for (const ty::Type a : t->args) s += key(a) + ",";
                s += ">";
            }
            return s;
        }
        case ty::TypeForm::Tuple: {
            std::string s = "(";
            for (const ty::Type a : t->args) s += key(a) + ",";
            return s + ")";
        }
        case ty::TypeForm::Function: {
            std::string s = "f(";
            for (std::size_t i = 0; i < t->args.size(); ++i) s += (t->inout[i] ? "&" : "") + key(t->args[i]) + ",";
            return s + ")" + key(t->result);
        }
        case ty::TypeForm::Existential: {
            std::string s = "any";
            for (const ty::Nominal* p : t->protocols) s += "." + std::to_string(p->id);
            return s;
        }
        case ty::TypeForm::Metatype: return "type:" + key(t->args[0]);
        default: throw Error("a Swift type is not known where C needs it: " + ty::to_text(t));
    }
}
std::string Lower::tag_of(ty::Type t) {
    std::string& tag = tags[key(t)];
    if (tag.empty()) tag = std::to_string(tags.size()) + "_" + readable(ty::to_text(t));
    return tag;
}

Lower::EnumForm Lower::enum_form(ty::Type t) {
    if (t->form != ty::TypeForm::Nominal || t->nominal->kind != TypeKind::Enum || t->nominal->prim != ty::Prim::None) return EnumForm::Not;
    if (is_optional(t)) {
        const ty::Type of = t->args[0];
        if (is_class(of) || of->form == ty::TypeForm::Function) return EnumForm::Pointer;
        if (is_existential(of)) return EnumForm::Any;
        return EnumForm::Tagged;
    }
    const bool plain = std::ranges::all_of(sema.layout(t).cases, [](const ty::Case& c) { return c.values.empty(); });
    return plain ? EnumForm::Plain : EnumForm::Tagged;
}

Lower::Shape Lower::shape(ty::Type t) {
    const std::string k = key(t);
    if (const auto at = shapes.find(k); at != shapes.end()) return at->second;
    shapes[k] = Shape::Held;   // (what is inside itself is behind a box)
    const auto any_held = [&](const std::vector<ty::Type>& list) { return std::ranges::any_of(list, [&](ty::Type x) { return shape(x) != Shape::Trivial; }); };
    const Shape s = [&] {
        if (t->form == ty::TypeForm::Existential) return Shape::Held;
        if (t->form == ty::TypeForm::Function) return Shape::Counted;
        if (t->form == ty::TypeForm::Metatype) return Shape::Trivial;
        if (t->form == ty::TypeForm::Tuple) return any_held(t->args) ? Shape::Held : Shape::Trivial;
        const ty::Prim p = prim_of(t);
        if (p == ty::Prim::String || p == ty::Prim::Character || p == ty::Prim::Buffer || is_class(t)) return Shape::Counted;
        if (p != ty::Prim::None) return Shape::Trivial;
        switch (enum_form(t)) {
            case EnumForm::Plain: return Shape::Trivial;
            case EnumForm::Pointer: return Shape::Counted;
            case EnumForm::Any: return Shape::Held;
            case EnumForm::Tagged: return std::ranges::any_of(sema.layout(t).cases, [&](const ty::Case& c) { return c.indirect || any_held(c.values); }) ? Shape::Held : Shape::Trivial;
            case EnumForm::Not: break;
        }
        return std::ranges::any_of(sema.layout(t).fields, [&](const ty::Field& f) { return f.weak || f.unowned || shape(f.type) != Shape::Trivial; }) ? Shape::Held : Shape::Trivial;
    }();
    return shapes[k] = s;
}

ir::TypeP Lower::ctype(ty::Type t) {
    const std::string k = key(t);
    if (const auto at = ctypes.find(k); at != ctypes.end()) return at->second;
    const auto done = [&](ir::TypeP c) { return ctypes[k] = std::move(c); };
    if (is_void(t)) return done(int_());
    if (t->form == ty::TypeForm::Function) return done(ptr(named("sw_closure")));
    if (t->form == ty::TypeForm::Existential) return done(named("sw_any"));
    if (t->form == ty::TypeForm::Metatype) return done(ptr(named("sw_type")));
    if (t->form == ty::TypeForm::Tuple) {
        const std::string n = "T" + tag_of(t);
        std::vector<std::pair<std::string, ir::TypeP>> fields;
        for (std::size_t i = 0; i < t->args.size(); ++i) fields.emplace_back("v" + std::to_string(i), ctype(t->args[i]));
        add_struct(n, "struct", fields);
        return done(named(n));
    }
    const ty::Prim p = prim_of(t);
    if (p == ty::Prim::String || p == ty::Prim::Character) return done(ptr(named("sw_string")));
    if (p == ty::Prim::Buffer) return done(ptr(named("sw_buffer")));
    if (p == ty::Prim::Pointer) return done(ptr(ctype(t->args[0])));
    if (p == ty::Prim::Never) return done(int_());
    if (p != ty::Prim::None) return done(prim(c_prim(p)));
    if (is_class(t)) {
        const std::string n = "C" + tag_of(t);
        work.push_back([this, t] { (void)class_struct(t); });
        return done(ptr(named(n)));
    }
    switch (enum_form(t)) {
        case EnumForm::Plain: return done(int_());
        case EnumForm::Pointer: return done(ctype(t->args[0]));
        case EnumForm::Any: return done(named("sw_any"));
        case EnumForm::Tagged: {
            const std::string n = "E" + tag_of(t), u = "U" + tag_of(t);
            ctypes[k] = named(n);
            const ty::Layout& l = sema.layout(t);
            std::vector<std::pair<std::string, ir::TypeP>> cases;
            for (std::size_t c = 0; c < l.cases.size(); ++c) {
                if (l.cases[c].values.empty()) continue;
                const std::string part = "P" + tag_of(t) + "_" + std::to_string(c);
                if (l.cases[c].indirect) {
                    cases.emplace_back("c" + std::to_string(c), ptr(named("sw_obj")));
                    work.push_back([this, t, c, part] {
                        std::vector<std::pair<std::string, ir::TypeP>> values;
                        const auto list = sema.layout(t).cases[c].values;
                        for (std::size_t i = 0; i < list.size(); ++i) values.emplace_back("v" + std::to_string(i), ctype(list[i]));
                        add_struct(part, "struct", values);
                        add_struct("B" + part, "struct", {{"head", named("sw_obj")}, {"value", named(part)}});
                    });
                    continue;
                }
                std::vector<std::pair<std::string, ir::TypeP>> values;
                for (std::size_t i = 0; i < l.cases[c].values.size(); ++i) values.emplace_back("v" + std::to_string(i), ctype(l.cases[c].values[i]));
                add_struct(part, "struct", values);
                cases.emplace_back("c" + std::to_string(c), named(part));
            }
            add_struct(u, "union", cases);
            add_struct(n, "struct", {{"tag", int_()}, {"u", named(u)}});
            return ctypes[k];
        }
        case EnumForm::Not: break;
    }
    const std::string n = "S" + tag_of(t);
    const ty::Layout& l = sema.layout(t);
    std::vector<std::pair<std::string, ir::TypeP>> fields;
    for (std::size_t i = 0; i < l.fields.size(); ++i) fields.emplace_back(field_name(t, i), l.fields[i].weak || l.fields[i].unowned ? ptr(named("sw_obj")) : ctype(l.fields[i].type));
    add_struct(n, "struct", fields);
    return done(named(n));
}
std::string Lower::field_name(ty::Type t, std::size_t i) { return "m_" + readable(sema.layout(t).fields[i].name) + (readable(sema.layout(t).fields[i].name) == sema.layout(t).fields[i].name ? "" : std::to_string(i)); }
ty::Type Lower::field_type(ty::Type t, std::size_t i) { return sema.layout(t).fields[i].type; }
std::string Lower::class_struct(ty::Type t) {
    const std::string n = "C" + tag_of(t);
    if (!class_ready.insert(n).second) return n;
    const ty::Layout& l = sema.layout(t);
    std::vector<std::pair<std::string, ir::TypeP>> fields{{"head", named("sw_obj")}};
    for (std::size_t i = 0; i < l.fields.size(); ++i) fields.emplace_back(field_name(t, i), l.fields[i].weak || l.fields[i].unowned ? ptr(named("sw_obj")) : ctype(l.fields[i].type));
    add_struct(n, "struct", fields);
    return n;
}
N Lower::payload(N v, ty::Type t, std::size_t c, std::size_t i) {
    const EnumForm form = enum_form(t);
    if (form == EnumForm::Pointer || form == EnumForm::Any) return v;
    const ty::Case& k = sema.layout(t).cases[c];
    const std::string part = "P" + tag_of(t) + "_" + std::to_string(c);
    (void)ctype(t);
    N u = field(v, "u", named("U" + tag_of(t)));
    N values = k.indirect ? field(deref(cast(field(u, "c" + std::to_string(c), ptr(named("sw_obj"))), ptr(named("B" + part)))), "value", named(part)) : field(u, "c" + std::to_string(c), named(part));
    return field(values, "v" + std::to_string(i), ctype(k.values[i]));
}
std::string Lower::box_struct(ty::Type t) {
    std::string& n = made["box " + key(t)];
    if (n.empty()) {
        n = "V" + tag_of(t);
        const std::string name_ = n;
        const ir::TypeP inside_ = ctype(t);
        add_struct(name_, "struct", {{"head", named("sw_obj")}, {"value", inside_}});
        return name_;
    }
    return n;
}
std::string Lower::type_name(ty::Type t) {
    if (t->form != ty::TypeForm::Nominal) return ty::to_text(t);
    if (t->nominal->of_prelude) {
        if (t->args.empty()) return t->nominal->path;
        std::string s = t->nominal->path + "<";
        for (std::size_t i = 0; i < t->args.size(); ++i) s += (i > 0 ? ", " : "") + type_name(t->args[i]);
        return s + ">";
    }
    return ty::to_text(t);
}

N Lower::zero(ty::Type t) {
    const ir::TypeP c = ctype(t);
    if (!std::holds_alternative<ir::ClassType>(c->body)) return make(ir::Lit{.value = std::int64_t{0}}, c);
    std::string& n = made["zero " + key(t)];
    if (n.empty()) {
        n = "zero_" + tag_of(t);
        add_variable(n, c, nullptr);
    }
    return name(n, c);
}
void Lower::clear(N place) { run(call("sw_clear", {cast(address(place), void_ptr()), make(ir::SizeOf{.of = place->type}, int_())}, ir::void_type())); }

std::string Lower::string_literal(const std::string& text) {
    std::string& n = literals[text];
    if (!n.empty()) return n;
    n = "text_" + std::to_string(literals.size()) + (readable(text).empty() ? "" : "_" + readable(text).substr(0, 20));
    const std::string type = "sw_text" + std::to_string(text.size());
    const ir::TypeP chars = ir::make_type(ir::ArrayType{.elem = prim(ir::Prim::Char), .count = text.size() + 1});
    if (made.try_emplace(type, type).second) add_struct(type, "struct", {{"head", named("sw_obj")}, {"size", int_()}, {"room", int_()}, {"text", chars}});
    N head = make(ir::NewArray{.init = {address(name("sw_string_type", named("sw_type"))), num(kForever), num(0), num(0)}}, named("sw_obj"));
    add_variable(n, named(type), make(ir::NewArray{.init = {head, num(static_cast<std::int64_t>(text.size())), num(0), make(ir::Lit{.value = text}, chars)}}, named(type)));
    return n;
}

// ---- copying and letting go

std::string Lower::copy_function(ty::Type t) {
    std::string& n = made["copy " + key(t)];
    if (!n.empty()) return n;
    n = "copy_" + tag_of(t);
    const std::string mine = n;
    work.push_back([this, t, mine] {
        const ir::TypeP p = ptr(ctype(t));
        writing(mine, ir::void_type(), {param("at", void_ptr())}, [&] {
            N v = deref(keep(cast(name("at", void_ptr()), p), "v"));
            if (shape(t) == Shape::Counted) return run(call("sw_retain", {cast(v, void_ptr())}, ir::void_type()));
            if (is_existential(t) || enum_form(t) == EnumForm::Any) return run(call("sw_retain", {cast(field(v, "box", ptr(named("sw_obj"))), void_ptr())}, ir::void_type()));
            const auto each = [&](N place, ty::Type of) {
                if (shape(of) != Shape::Trivial) retain(place, of);
            };
            if (t->form == ty::TypeForm::Tuple) {
                for (std::size_t i = 0; i < t->args.size(); ++i) each(field(v, "v" + std::to_string(i), ctype(t->args[i])), t->args[i]);
                return;
            }
            const ty::Layout& l = sema.layout(t);
            if (enum_form(t) == EnumForm::Tagged) {
                for (std::size_t c = 0; c < l.cases.size(); ++c) {
                    if (l.cases[c].indirect) {
                        if (!l.cases[c].values.empty()) if_(binary("==", case_of(v, t), num(static_cast<std::int64_t>(c)), int_()), [&] { run(call("sw_retain", {cast(field(field(v, "u", named("U" + tag_of(t))), "c" + std::to_string(c), ptr(named("sw_obj"))), void_ptr())}, ir::void_type())); });
                    } else if (std::ranges::any_of(l.cases[c].values, [&](ty::Type x) { return shape(x) != Shape::Trivial; }))
                        if_(binary("==", case_of(v, t), num(static_cast<std::int64_t>(c)), int_()), [&] {
                            for (std::size_t i = 0; i < l.cases[c].values.size(); ++i) each(payload(v, t, c, i), l.cases[c].values[i]);
                        });
                }
                return;
            }
            for (std::size_t i = 0; i < l.fields.size(); ++i) {
                if (l.fields[i].weak || l.fields[i].unowned) run(call("sw_weak_retain", {cast(field(v, field_name(t, i), ptr(named("sw_obj"))), void_ptr())}, ir::void_type()));
                else each(field(v, field_name(t, i), ctype(l.fields[i].type)), l.fields[i].type);
            }
        });
    });
    return mine;
}
std::string Lower::drop_function(ty::Type t) {
    std::string& n = made["drop " + key(t)];
    if (!n.empty()) return n;
    n = "drop_" + tag_of(t);
    const std::string mine = n;
    work.push_back([this, t, mine] {
        const ir::TypeP p = ptr(ctype(t));
        writing(mine, ir::void_type(), {param("at", void_ptr())}, [&] {
            N v = deref(keep(cast(name("at", void_ptr()), p), "v"));
            if (shape(t) == Shape::Counted) return run(call("sw_release", {cast(v, void_ptr())}, ir::void_type()));
            if (is_existential(t) || enum_form(t) == EnumForm::Any) return run(call("sw_release", {cast(field(v, "box", ptr(named("sw_obj"))), void_ptr())}, ir::void_type()));
            const auto each = [&](N place, ty::Type of) {
                if (shape(of) != Shape::Trivial) drop(place, of);
            };
            if (t->form == ty::TypeForm::Tuple) {
                for (std::size_t i = 0; i < t->args.size(); ++i) each(field(v, "v" + std::to_string(i), ctype(t->args[i])), t->args[i]);
                return;
            }
            const ty::Layout& l = sema.layout(t);
            if (enum_form(t) == EnumForm::Tagged) {
                for (std::size_t c = 0; c < l.cases.size(); ++c) {
                    if (l.cases[c].indirect) {
                        if (!l.cases[c].values.empty()) if_(binary("==", case_of(v, t), num(static_cast<std::int64_t>(c)), int_()), [&] { run(call("sw_release", {cast(field(field(v, "u", named("U" + tag_of(t))), "c" + std::to_string(c), ptr(named("sw_obj"))), void_ptr())}, ir::void_type())); });
                    } else if (std::ranges::any_of(l.cases[c].values, [&](ty::Type x) { return shape(x) != Shape::Trivial; }))
                        if_(binary("==", case_of(v, t), num(static_cast<std::int64_t>(c)), int_()), [&] {
                            for (std::size_t i = 0; i < l.cases[c].values.size(); ++i) each(payload(v, t, c, i), l.cases[c].values[i]);
                        });
                }
                return;
            }
            for (std::size_t i = 0; i < l.fields.size(); ++i) {
                if (l.fields[i].weak || l.fields[i].unowned) run(call("sw_weak_release", {cast(field(v, field_name(t, i), ptr(named("sw_obj"))), void_ptr())}, ir::void_type()));
                else each(field(v, field_name(t, i), ctype(l.fields[i].type)), l.fields[i].type);
            }
        });
    });
    return mine;
}
void Lower::retain(N place, ty::Type t) {
    if (shape(t) == Shape::Trivial) return;
    if (shape(t) == Shape::Counted) return run(call("sw_retain", {cast(place, void_ptr())}, ir::void_type()));
    if (is_existential(t) || enum_form(t) == EnumForm::Any) return run(call("sw_retain", {cast(field(place, "box", ptr(named("sw_obj"))), void_ptr())}, ir::void_type()));
    run(call(copy_function(t), {cast(address(place), void_ptr())}, ir::void_type()));
}
void Lower::drop(N place, ty::Type t) {
    if (shape(t) == Shape::Trivial) return;
    if (shape(t) == Shape::Counted) return run(call("sw_release", {cast(place, void_ptr())}, ir::void_type()));
    if (is_existential(t) || enum_form(t) == EnumForm::Any) return run(call("sw_release", {cast(field(place, "box", ptr(named("sw_obj"))), void_ptr())}, ir::void_type()));
    run(call(drop_function(t), {cast(address(place), void_ptr())}, ir::void_type()));
}
void Lower::store(N place, N owned, ty::Type t) {
    if (shape(t) == Shape::Trivial) return set(place, owned);
    N before = keep(place, "old");
    set(place, owned);
    drop(before, t);
}

// ---- what every value can be asked: its text, whether it equals another, its hash

std::string Lower::show_function(ty::Type t) {
    std::string& n = made["show " + key(t) + (t->form == ty::TypeForm::Nominal ? "" : ty::to_text(t))];
    if (!n.empty()) return n;
    const ty::Prim p = prim_of(t);
    if (p != ty::Prim::None && p != ty::Prim::Buffer && p != ty::Prim::Pointer && p != ty::Prim::Never) return n = "sw_show_" + std::string(prim_word(p));
    n = "show_" + tag_of(t);
    const std::string mine = n;
    work.push_back([this, t, mine] {
        const ir::TypeP out_type = ptr(ptr(named("sw_string")));
        writing(mine, ir::void_type(), {param("out", out_type), param("at", void_ptr()), param("debug", int_())}, [&] {
            N out = name("out", out_type);
            N v = deref(keep(cast(name("at", void_ptr()), ptr(ctype(t))), "v"));
            const auto text = [&](const std::string& s) { run(call("sw_show_text", {out, make(ir::Lit{.value = s}, ptr(prim(ir::Prim::Char)))}, ir::void_type())); };
            const auto show = [&](N place, ty::Type of) { run(call(show_function(of), {out, cast(address(place), void_ptr()), num(1)}, ir::void_type())); };
            const auto list = [&](N buffer, ty::Type of, const char* open_, const char* close_) {
                text(open_);
                run(call("sw_show_items", {out, buffer, function_name(show_function(of)), make(ir::SizeOf{.of = ctype(of)}, int_())}, ir::void_type()));
                text(close_);
            };
            if (is_existential(t)) return run(call("sw_show_any", {out, address(v), name("debug", int_())}, ir::void_type()));
            if (t->form == ty::TypeForm::Function) return text("(Function)");
            if (t->form == ty::TypeForm::Metatype) return run(call("sw_show_text", {out, field(deref(v), "name", ptr(prim(ir::Prim::Char)))}, ir::void_type()));
            if (t->form == ty::TypeForm::Tuple) {
                text("(");
                for (std::size_t i = 0; i < t->args.size(); ++i) {
                    if (i > 0) text(", ");
                    if (i < t->labels.size() && !t->labels[i].empty()) text(t->labels[i] + ": ");
                    show(field(v, "v" + std::to_string(i), ctype(t->args[i])), t->args[i]);
                }
                return text(")");
            }
            if (prim_of(t) != ty::Prim::None) return text("(" + type_name(t) + ")");
            if (is(t, "Array")) return list(field(v, "m_buffer0", ptr(named("sw_buffer"))), t->args[0], "[", "]");
            if (is(t, "ArraySlice")) {
                const ty::Type whole = field_type(t, 0);
                text("[");
                run(call("sw_show_some", {out, field(field(v, field_name(t, 0), ctype(whole)), field_name(whole, 0), ptr(named("sw_buffer"))), field(v, field_name(t, 1), long_()), field(v, field_name(t, 2), long_()), function_name(show_function(t->args[0])), make(ir::SizeOf{.of = ctype(t->args[0])}, int_())}, ir::void_type()));
                return text("]");
            }
            if (is(t, "Set")) {
                const ty::Type whole = field_type(t, 0);
                return list(field(field(v, field_name(t, 0), ctype(whole)), field_name(whole, 0), ptr(named("sw_buffer"))), t->args[0], "[", "]");
            }
            if (is(t, "Dictionary")) {
                const ty::Type keys = field_type(t, 0), values_ = field_type(t, 1);
                const auto buffer = [&](std::size_t i, ty::Type whole) { return field(field(v, field_name(t, i), ctype(whole)), field_name(whole, 0), ptr(named("sw_buffer"))); };
                return run(call("sw_show_pairs", {out, buffer(0, keys), function_name(show_function(t->args[0])), make(ir::SizeOf{.of = ctype(t->args[0])}, int_()), buffer(1, values_), function_name(show_function(t->args[1])), make(ir::SizeOf{.of = ctype(t->args[1])}, int_())}, ir::void_type()));
            }
            // its own words
            const auto own_words = [&](const char* protocol, const char* property) {
                if (!sema.conforms(t, sema.protocol(protocol))) return false;
                N s = nullptr;
                if (const ty::Function* f = sema.method(t, property, 0)) {
                    N self = f->self_by_address ? address(v) : is_class(t) && f->self != t ? cast(v, ctype(f->self)) : v;
                    N code = is_class(t) ? code_of(f, self) : nullptr;   // (a class below may say it otherwise)
                    s = own(code != nullptr ? call_pointer(code, {self}, ctype(f->result)) : call(function(f), {self}, ctype(f->result)), f->result).node;
                } else {
                    const ty::Layout& l = sema.layout(t);
                    for (std::size_t i = 0; i < l.fields.size(); ++i)
                        if (l.fields[i].name == property) s = is_class(t) ? field(deref(cast(v, ptr(named(class_struct(t))))), field_name(t, i), ctype(l.fields[i].type)) : field(v, field_name(t, i), ctype(l.fields[i].type));
                }
                if (s == nullptr) return false;
                run(call("sw_string_append", {out, s}, ir::void_type()));
                return true;
            };
            if (sema.conforms(t, sema.protocol("CustomDebugStringConvertible"))) {
                bool said = false;
                if_(name("debug", int_()), [&] {
                    said = own_words("CustomDebugStringConvertible", "debugDescription");
                    if (said) leave_function(nullptr);
                });
            }
            if (own_words("CustomStringConvertible", "description") || own_words("CustomDebugStringConvertible", "debugDescription")) return;
            if (is_class(t)) return run(call("sw_show_text", {out, field(deref(class_of(v)), "path", ptr(prim(ir::Prim::Char)))}, ir::void_type()));
            const ty::Layout& l = sema.layout(t);
            const EnumForm form = enum_form(t);
            if (is_optional(t)) {
                return if_else(has(v, t), [&] {
                    text("Optional(");
                    show(inside(v, t), t->args[0]);
                    text(")");
                }, [&] { text("nil"); });
            }
            // inside another value it is shown by its whole name: `[main.Suit.hearts]`
            const std::string arguments = t->args.empty() ? "" : type_name(t).substr(type_name(t).find('<'));
            const bool ours = !t->nominal->of_prelude;
            if (form != EnumForm::Not) {
                if (ours) if_(name("debug", int_()), [&] { text(sema.module_name() + "." + type_name(t) + "."); });
                for (std::size_t c = 0; c < l.cases.size(); ++c)
                    if_(binary("==", case_of(v, t), num(static_cast<std::int64_t>(c)), int_()), [&] {
                        text(l.cases[c].name);
                        if (l.cases[c].values.empty()) return;
                        text("(");
                        for (std::size_t i = 0; i < l.cases[c].values.size(); ++i) {
                            if (i > 0) text(", ");
                            if (!l.cases[c].labels[i].empty()) text(l.cases[c].labels[i] + ": ");
                            show(payload(v, t, c, i), l.cases[c].values[i]);
                        }
                        text(")");
                    });
                return;
            }
            if (ours) if_else(name("debug", int_()), [&] { text(sema.module_name() + "." + type_name(t) + "("); }, [&] { text(t->nominal->name + arguments + "("); });
            else text(t->nominal->name + arguments + "(");
            for (std::size_t i = 0; i < l.fields.size(); ++i) {
                text((i > 0 ? ", " : "") + l.fields[i].name + ": ");
                if (l.fields[i].weak || l.fields[i].unowned) text("(weak)");
                else show(field(v, field_name(t, i), ctype(l.fields[i].type)), l.fields[i].type);
            }
            text(")");
        });
    });
    return mine;
}

std::string Lower::equal_function(ty::Type t) {
    std::string& n = made["equal " + key(t)];
    if (!n.empty()) return n;
    const ty::Prim p = prim_of(t);
    if (p != ty::Prim::None && p != ty::Prim::Buffer && p != ty::Prim::Pointer && p != ty::Prim::Never) return n = "sw_equal_" + std::string(prim_word(p));
    n = "equal_" + tag_of(t);
    const std::string mine = n;
    work.push_back([this, t, mine] {
        writing(mine, int_(), {param("left", void_ptr()), param("right", void_ptr())}, [&] {
            N a = deref(keep(cast(name("left", void_ptr()), ptr(ctype(t))), "a"));
            N b = deref(keep(cast(name("right", void_ptr()), ptr(ctype(t))), "b"));
            const auto differ = [&](N test) { if_(test, [&] { leave_function(num(0)); }); };
            const auto each = [&](N x, N y, ty::Type of) { differ(not_(call(equal_function(of), {cast(address(x), void_ptr()), cast(address(y), void_ptr())}, int_()))); };
            if (t->form == ty::TypeForm::Nominal && !is_optional(t))
                if (const ty::Function* f = sema.method(t, "==", 2)) {
                    std::vector<N> args{a, b};
                    return leave_function(keep(cast(call(function(f), args, bool_()), int_())));
                }
            if (t->form == ty::TypeForm::Metatype || is_class(t) || t->form == ty::TypeForm::Function) return leave_function(binary("==", a, b, int_()));
            if (is_existential(t)) return leave_function(keep(call("sw_equal_any", {address(a), address(b)}, int_())));
            if (t->form == ty::TypeForm::Tuple) {
                for (std::size_t i = 0; i < t->args.size(); ++i) each(field(a, "v" + std::to_string(i), ctype(t->args[i])), field(b, "v" + std::to_string(i), ctype(t->args[i])), t->args[i]);
                return leave_function(num(1));
            }
            if (is_optional(t)) {
                differ(binary("!=", has(a, t), has(b, t), int_()));
                if_(has(a, t), [&] { each(inside(a, t), inside(b, t), t->args[0]); });
                return leave_function(num(1));
            }
            const ty::Layout& l = sema.layout(t);
            if (enum_form(t) != EnumForm::Not) {
                differ(binary("!=", case_of(a, t), case_of(b, t), int_()));
                for (std::size_t c = 0; c < l.cases.size(); ++c)
                    if (!l.cases[c].values.empty())
                        if_(binary("==", case_of(a, t), num(static_cast<std::int64_t>(c)), int_()), [&] {
                            for (std::size_t i = 0; i < l.cases[c].values.size(); ++i) each(payload(a, t, c, i), payload(b, t, c, i), l.cases[c].values[i]);
                        });
            } else
                for (std::size_t i = 0; i < l.fields.size(); ++i) each(field(a, field_name(t, i), ctype(l.fields[i].type)), field(b, field_name(t, i), ctype(l.fields[i].type)), l.fields[i].type);
            leave_function(num(1));
        });
    });
    return mine;
}

std::string Lower::hash_function(ty::Type t) {
    std::string& n = made["hash " + key(t)];
    if (!n.empty()) return n;
    const ty::Prim p = prim_of(t);
    if (p != ty::Prim::None && p != ty::Prim::Buffer && p != ty::Prim::Pointer && p != ty::Prim::Never) return n = "sw_hash_" + std::string(prim_word(p));
    n = "hash_" + tag_of(t);
    const std::string mine = n;
    work.push_back([this, t, mine] {
        writing(mine, long_(), {param("at", void_ptr())}, [&] {
            N v = deref(keep(cast(name("at", void_ptr()), ptr(ctype(t))), "v"));
            if (t->form == ty::TypeForm::Nominal && !is_optional(t))
                if (const ty::Function* f = sema.method(t, "hash", 1); f != nullptr && !(f->decl != nullptr && sema.is_default_hash(f->decl))) {
                    const ty::Type hasher = sema.named("Hasher");
                    N h = fresh(ctype(hasher), "h");
                    clear(h);
                    set(field(h, field_name(hasher, 0), long_()), num(0x1505, long_()));
                    N self = f->self_by_address ? address(v) : is_class(t) && f->self != t ? cast(v, ctype(f->self)) : v;
                    run(call(function(f), {self, address(h)}, ir::void_type()));
                    return leave_function(field(h, field_name(hasher, 0), long_()));
                }
            if (is_existential(t)) return leave_function(keep(call("sw_hash_any", {address(v)}, long_())));
            if (t->form == ty::TypeForm::Metatype || is_class(t)) return leave_function(keep(call("sw_hash_pointer", {cast(v, void_ptr())}, long_())));
            N h = fresh(long_(), "h");
            set(h, num(0x1505, long_()));
            const auto mix = [&](N x) { set(h, call("sw_mix", {h, x}, long_())); };
            const auto each = [&](N place, ty::Type of) { mix(call(hash_function(of), {cast(address(place), void_ptr())}, long_())); };
            if (t->form == ty::TypeForm::Tuple)
                for (std::size_t i = 0; i < t->args.size(); ++i) each(field(v, "v" + std::to_string(i), ctype(t->args[i])), t->args[i]);
            else if (is_optional(t)) if_(has(v, t), [&] { each(inside(v, t), t->args[0]); });
            else {
                const ty::Layout& l = sema.layout(t);
                if (enum_form(t) != EnumForm::Not) {
                    mix(cast(case_of(v, t), long_()));
                    for (std::size_t c = 0; c < l.cases.size(); ++c)
                        if (!l.cases[c].values.empty())
                            if_(binary("==", case_of(v, t), num(static_cast<std::int64_t>(c)), int_()), [&] {
                                for (std::size_t i = 0; i < l.cases[c].values.size(); ++i) each(payload(v, t, c, i), l.cases[c].values[i]);
                            });
                } else
                    for (std::size_t i = 0; i < l.fields.size(); ++i) each(field(v, field_name(t, i), ctype(l.fields[i].type)), l.fields[i].type);
            }
            leave_function(h);
        });
    });
    return mine;
}

// ---- descriptors and tables

std::string Lower::descriptor(ty::Type t) {
    std::string& n = made["type " + key(t)];
    if (n.empty()) {
        n = "type_" + tag_of(t);
        const std::string mine = n;
        described.emplace_back(mine, t);
        return mine;
    }
    return n;
}
// A buffer of elements: only what letting it go needs.
std::string Lower::buffer_descriptor(ty::Type element) {
    std::string& n = made["buffer " + key(element)];
    if (!n.empty()) return n;
    n = "buffer_" + tag_of(element);
    const std::string mine = n;
    const std::string text = shape(element) == Shape::Trivial ? "" : drop_function(element);
    const auto word = [&](const std::string& s) { return make(ir::Lit{.value = s}, ptr(prim(ir::Prim::Char))); };
    N none = num(0);
    add_variable(mine, named("sw_type"), make(ir::NewArray{.init = {word("Buffer"), word("Buffer"), none, num(0), make(ir::SizeOf{.of = ctype(element)}, int_()), num(2), none, none, text.empty() ? none : function_name(text)}}, named("sw_type")));
    return mine;
}
void Lower::fill_descriptor(const std::string& n, ty::Type t) {
    const auto word = [&](const std::string& s) { return make(ir::Lit{.value = s}, ptr(prim(ir::Prim::Char))); };
    N none = num(0);
    N base = none, slots = none, drop_ = none, size = nullptr;
    if (is_class(t)) {
        const std::string c = class_struct(t);
        size = make(ir::SizeOf{.of = named(c)}, int_());
        const ty::Layout& l = sema.layout(t);
        if (l.base != nullptr) base = address(name(descriptor(l.base), named("sw_type")));
        std::vector<N> list;
        for (const ty::Function* f : sema.slots(t)) list.push_back(f == nullptr ? none : function_name(function(f)));
        if (!list.empty()) {
            const std::string s = "slots_" + tag_of(t);
            const ir::TypeP type = ir::make_type(ir::ArrayType{.elem = void_ptr(), .count = list.size()});
            add_variable(s, type, make(ir::NewArray{.init = std::move(list)}, type));
            slots = name(s, type);
        }
        const std::string d = "end_" + tag_of(t);
        drop_ = function_name(d);
        work.push_back([this, t, d, c] {
            writing(d, ir::void_type(), {param("at", void_ptr())}, [&] {
                N v = deref(keep(cast(name("at", void_ptr()), ptr(named(c))), "v"));
                const ty::Layout& k = sema.layout(t);
                const std::size_t inherited = k.base != nullptr ? sema.layout(k.base).fields.size() : 0;
                if (k.deinit != nullptr) run(call(function(k.deinit), {address(v)}, ir::void_type()));
                for (std::size_t i = inherited; i < k.fields.size(); ++i) {
                    if (k.fields[i].weak || k.fields[i].unowned) run(call("sw_weak_release", {cast(field(v, field_name(t, i), ptr(named("sw_obj"))), void_ptr())}, ir::void_type()));
                    else if (shape(k.fields[i].type) != Shape::Trivial) drop(field(v, field_name(t, i), ctype(k.fields[i].type)), k.fields[i].type);
                }
                if (k.base != nullptr) {
                    (void)descriptor(k.base);
                    run(call("end_" + tag_of(k.base), {name("at", void_ptr())}, ir::void_type()));
                }
            });
        });
    } else {
        size = make(ir::SizeOf{.of = named(box_struct(t))}, int_());
        if (shape(t) != Shape::Trivial) {
            const std::string d = "end_" + tag_of(t), b = box_struct(t);
            drop_ = function_name(d);
            work.push_back([this, t, d, b] {
                writing(d, ir::void_type(), {param("at", void_ptr())}, [&] { drop(field(deref(cast(name("at", void_ptr()), ptr(named(b)))), "value", ctype(t)), t); });
            });
        }
    }
    const bool equatable = t->form == ty::TypeForm::Nominal && sema.conforms(t, sema.protocol("Equatable"));
    const bool hashable = t->form == ty::TypeForm::Nominal && sema.conforms(t, sema.protocol("Hashable"));
    N copy = shape(t) == Shape::Trivial ? none : function_name(copy_function(t));
    N show = function_name(show_function(t));
    N equal = equatable ? function_name(equal_function(t)) : none;
    N hash = hashable ? function_name(hash_function(t)) : none;
    N tables = name("tables_" + tag_of(t), ptr(named("sw_table_of")));   // (written last: program)
    const std::string path = t->form == ty::TypeForm::Nominal && !t->nominal->of_prelude ? sema.module_name() + "." + type_name(t) : type_name(t);
    add_variable(n, named("sw_type"), make(ir::NewArray{.init = {word(type_name(t)), word(path), base, size, make(ir::SizeOf{.of = ctype(t)}, int_()), num(is_class(t) ? 1 : 0), slots, tables, drop_, copy, show, equal, hash}}, named("sw_type")));
}

// What a value of the protocols calls: for each requirement a function that is given the box.
std::string Lower::table(ty::Type t, ty::Type existential) {
    const auto list = sema.requirements(existential);
    if (list.empty()) return "";
    std::string& n = made["table " + key(t) + " " + key(existential)];
    if (!n.empty()) return n;
    n = "table_" + tag_of(t) + "_as_" + std::to_string(made.size());
    const std::string mine = n;
    std::vector<N> parts;
    for (const ty::Requirement& r : list) parts.push_back(r.type == nullptr ? num(0) : function_name(witness_thunk(t, r)));
    const ir::TypeP type = ir::make_type(ir::ArrayType{.elem = void_ptr(), .count = parts.size()});
    add_variable(mine, type, make(ir::NewArray{.init = std::move(parts)}, type));
    return mine;
}
std::string Lower::dynamic_table(ty::Type existential) {
    std::string& n = made["dynamic " + key(existential)];
    if (n.empty()) {
        dynamic_tables.emplace_back(std::to_string(dynamic_tables.size() + 1), existential);
        n = dynamic_tables.back().first;
    }
    return n;
}

std::string Lower::witness_thunk(ty::Type t, const ty::Requirement& r) {
    std::string& n = made["thunk " + key(t) + " " + std::to_string(reinterpret_cast<std::uintptr_t>(r.member)) + " " + std::to_string(static_cast<int>(r.role))];
    if (!n.empty()) return n;
    n = "as_" + readable(r.protocol->name) + "_" + readable(r.member->name) + "_" + std::to_string(made.size());
    const std::string mine = n;
    work.push_back([this, t, r, mine] {
        std::vector<N> params{param("box", ptr(named("sw_obj")))};
        std::vector<N> args;
        for (std::size_t i = 0; i < r.type->args.size(); ++i) {
            const ir::TypeP p = r.type->inout[i] ? ptr(ctype(r.type->args[i])) : ctype(r.type->args[i]);
            params.push_back(param("a" + std::to_string(i), p));
            args.push_back(name("a" + std::to_string(i), p));
        }
        writing(mine, result_type(r.type->result), std::move(params), [&] {
            N box = name("box", ptr(named("sw_obj")));
            N self = is_class(t) ? cast(box, ctype(t)) : field(deref(cast(box, ptr(named(box_struct(t))))), "value", ctype(t));
            const ty::Function* f = sema.witness(t, r);
            if (f == nullptr) {   // a stored property
                const ty::Layout& l = sema.layout(t);
                for (std::size_t i = 0; i < l.fields.size(); ++i) {
                    if (l.fields[i].name != r.member->name) continue;
                    N at = field(is_class(t) ? deref(cast(self, ptr(named(class_struct(t))))) : self, field_name(t, i), ctype(l.fields[i].type));
                    if (r.role == ty::Role::Getter) return leave_function(take({at, false}, l.fields[i].type));
                    return store(at, take({args[0], false}, l.fields[i].type), l.fields[i].type);
                }
                throw Error("a property has no place: " + ty::to_text(t) + "." + r.member->name);
            }
            std::vector<N> all;
            N code = is_class(t) ? code_of(f, self) : nullptr;   // (a class below may have its own)
            if (!f->is_static) all.push_back(f->self_by_address ? address(self) : is_class(t) ? cast(self, ctype(f->self)) : self);
            all.insert(all.end(), args.begin(), args.end());
            const ir::TypeP result = result_type(f->result);
            N made_ = code != nullptr ? call_pointer(code, all, result) : call(function(f), all, result);
            if (is_void(f->result) || is_never(f->result)) return run(made_);
            leave_function(keep(made_));
        });
    });
    return mine;
}

// ---- static variables: made when first used

std::string Lower::global_place(const ty::Global* g, bool& direct) {
    const ty::Expr* first = sema.initial(g);
    const bool optional_ = is_optional(g->type) && first == nullptr;
    direct = optional_ || (first != nullptr && (std::holds_alternative<ty::BoolE>(first->form) || std::holds_alternative<ty::IntegerE>(first->form) || (std::holds_alternative<ty::FloatE>(first->form) && std::isfinite(std::get<ty::FloatE>(first->form).value))));
    std::string& n = global_names[g];
    if (!n.empty()) return n;
    const std::string mine = n = "g" + std::to_string(g->id) + "_" + readable(g->name);
    const ir::TypeP type = ctype(g->type);
    kept_globals.emplace_back(direct ? mine : mine + "_v", g->type);
    if (direct) {
        N init = nullptr;
        if (first != nullptr) {
            if (const auto* b = std::get_if<ty::BoolE>(&first->form)) init = num(b->value ? 1 : 0, type);
            else if (const auto* i = std::get_if<ty::IntegerE>(&first->form)) init = num(static_cast<std::int64_t>(i->value), type);
            else init = make(ir::Lit{.value = std::get<ty::FloatE>(first->form).value}, type);
        }
        add_variable(mine, type, init);
        return mine;
    }
    add_variable(mine + "_v", type, nullptr);
    add_variable(mine + "_made", int_(), nullptr);
    work.push_back([this, g, first, mine, type] {
        writing(mine, ptr(type), {}, [&] {
            w->result = nullptr;
            N at = name(mine + "_v", type);
            N made_ = name(mine + "_made", int_());
            if_(not_(made_), [&] {
                open(true);
                set(made_, num(1));
                if (first != nullptr) set(at, owned(first));
                close();
            });
            leave_function(address(at));
        });
    });
    return mine;
}

// ---- the whole

ir::Node* Lower::program() {
    ty::Function* start = sema.main();
    find_boxes(start->body);
    writing("sw_main", ir::void_type(), {}, [&] {
        w->owner = start;
        w->function = start;
        w->result = start->result;
        Target failed{new_label(), w->scopes.size()};
        w->catches.push_back(&failed);
        body(start->body);
        w->catches.pop_back();
        if (options.drop_globals) run(call("sw_drop_globals", {}, ir::void_type()));
        if (failed.used) {
            leave_function(nullptr);
            label(failed);
            run(call("sw_uncaught", {}, ir::void_type()));
        }
    });
    if (const auto* m = ir::get<ir::MethodDecl>(functions.back())) const_cast<ir::MethodDecl*>(m)->mods.clear();   // (the runtime calls it)
    // each step may ask for more
    std::size_t filled = 0;
    std::set<std::pair<std::string, std::string>> looked;
    std::map<std::string, std::vector<N>> tables;
    for (bool more = true; more;) {
        more = false;
        while (!work.empty()) {
            const auto next_ = std::move(work.front());
            work.pop_front();
            next_();
        }
        for (; filled < described.size(); ++filled) {
            const auto [n, t] = described[filled];
            fill_descriptor(n, t);
            more = true;
        }
        for (std::size_t d = 0; d < described.size(); ++d)
            for (std::size_t e = 0; e < dynamic_tables.size(); ++e) {
                const auto [n, t] = described[d];
                const auto [id, x] = dynamic_tables[e];
                if (!looked.emplace(n, id).second) continue;
                more = true;
                if (t->form != ty::TypeForm::Nominal || !std::ranges::all_of(x->protocols, [&](const ty::Nominal* p) { return sema.conforms(t, p); })) continue;
                const std::string at = table(t, x);
                tables[n].push_back(make(ir::NewArray{.init = {num(std::stoll(id)), at.empty() ? num(0) : name(at, ptr(void_ptr()))}}, named("sw_table_of")));
            }
    }
    for (const auto& [n, t] : described) {
        std::vector<N>& list = tables[n];
        list.push_back(make(ir::NewArray{.init = {num(0), num(0)}}, named("sw_table_of")));
        const ir::TypeP type = ir::make_type(ir::ArrayType{.elem = named("sw_table_of"), .count = list.size()});
        add_variable("tables_" + tag_of(t), type, make(ir::NewArray{.init = std::move(list)}, type));
    }
    if (options.drop_globals) {
        writing("sw_drop_globals", ir::void_type(), {}, [&] {
            for (std::size_t i = 0; i < kept_globals.size(); ++i) {
                const auto [n, t] = kept_globals[i];
                if (shape(t) != Shape::Trivial) store(name(n, ctype(t)), zero(t), t);
            }
        });
        while (!work.empty()) {
            const auto next_ = std::move(work.front());
            work.pop_front();
            next_();
        }
    }
    std::vector<N> all = std::move(structs);
    all.insert(all.end(), variables.begin(), variables.end());
    all.insert(all.end(), functions.begin(), functions.end());
    return make(ir::Unit{.path = "program.c", .imports = {"swift/runtime.h"}, .types = std::move(all), .lang = "c"});
}

ir::Node* lower(Arena& arena, Sema& sema, const LowerOptions& options) { return Lower(arena, sema, options).program(); }

}  // namespace cb::translate::frontends::swift
