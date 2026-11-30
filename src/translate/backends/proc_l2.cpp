// cb-unity: alone
// translate/backends/proc_l2.cpp -- see proc_l2.hpp.
#include "translate/backends/proc_l2.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <map>
#include <set>

#include "core/fs.hpp"
#include "core/text.hpp"
#include "translate/backends/toolfind.hpp"

namespace cb::translate::backends::proc_l2 {

namespace {

struct Ex {
    std::string code;
    bool atom = true;
    std::string at() const { return atom ? code : "(" + code + ")"; }
};

[[noreturn]] void decline(const std::string& why) { throw Decline(why); }
const ir::ClassType* class_type_of(const ir::TypeP& t) { return t ? std::get_if<ir::ClassType>(&t->body) : nullptr; }
const ir::PrimType* prim_of(const ir::TypeP& t) { return t ? std::get_if<ir::PrimType>(&t->body) : nullptr; }
bool is_string(const ir::TypeP& t) {
    const auto* c = class_type_of(t);
    return c != nullptr && (c->name == "System.String" || c->name == "java.lang.String");
}
bool is_void(const ir::TypeP& t) { return !t || std::holds_alternative<ir::VoidType>(t->body); }
bool has_mod(const std::vector<std::string>& mods, const char* m) { return std::find(mods.begin(), mods.end(), m) != mods.end(); }
int bits_of(ir::Prim p) {
    switch (p) {
        case ir::Prim::I8: case ir::Prim::U8: return 8;
        case ir::Prim::I16: case ir::Prim::U16: return 16;
        case ir::Prim::I32: case ir::Prim::U32: return 32;
        case ir::Prim::I64: case ir::Prim::U64: return 64;
        default: return 0;
    }
}
bool is_char_type(const ir::TypeP& t, const std::string& lang) {   // a Java or C# `char`: a 16-bit code unit
    const auto* p = prim_of(t);
    return p != nullptr && p->prim == ir::Prim::U16 && (p->encoding || lang == "java");
}
bool is_unsigned(ir::Prim p) { return p == ir::Prim::U8 || p == ir::Prim::U16 || p == ir::Prim::U32 || p == ir::Prim::U64; }

class Emitter {
public:
    Emitter(std::span<ir::Node* const> units, Dialect d) : units_(units), d_(d) {}

    std::vector<File> run() {
        collect();
        std::string code;
        for (const ir::MethodDecl* m : methods_) code += procedure(*m, false);
        std::string specs;
        if (d_ == Dialect::Ada)
            for (const ir::MethodDecl* m : methods_) specs += "    " + signature(*m) + ";\n";
        std::string globals;
        for (const ir::FieldDecl* f : fields_) globals += global_decl(*f);
        const bool coded = main_ != nullptr && !is_void(main_->ret);
        switch (d_) {
            case Dialect::Fortran: {
                std::string t = "! written by CodeBreaker's Fortran back end\nprogram app\n    implicit none\n" + globals + "contains\n" + code +
                                "    function cb_i(n) result(s)\n        integer(8), value :: n\n        character(len=:), allocatable :: s\n        character(len=24) :: b\n"
                                "        write(b, '(I0)') n\n        s = trim(b)\n    end function cb_i\nend program app\n";
                // the program's executable part sits before `contains`
                const std::string call = coded ? "    call exit(cb_main())\n" : "    call cb_main()\n";
                t.replace(t.find("contains\n"), 9, call + "contains\n");
                return {{"app.f90", t}};
            }
            case Dialect::Ada: {
                std::string array_types;
                for (const std::string& e : ada_arrays_) array_types += "    type Arr_" + e + " is array (Natural range <>) of " + e + ";\n    type Ref_" + e + " is access Arr_" + e + ";\n";
                std::string t = "--  written by CodeBreaker's Ada back end\nwith Ada.Text_IO;\nwith Ada.Command_Line;\nwith Ada.Strings.Unbounded;\nuse Ada.Strings.Unbounded;\n\nprocedure App is\n" + array_types + globals +
                                "    function Img (X : Long_Long_Integer) return String is\n        S : constant String := Long_Long_Integer'Image (X);\n    begin\n"
                                "        if S (S'First) = ' ' then\n            return S (S'First + 1 .. S'Last);\n        end if;\n        return S;\n    end Img;\n" +
                                specs + code + "begin\n" +
                                (coded ? "    Ada.Command_Line.Set_Exit_Status (Ada.Command_Line.Exit_Status (Cb_Main));\n" : "    Cb_Main;\n") + "end App;\n";
                return {{"app.adb", t}};
            }
            case Dialect::Zig: {
                std::string t = "// written by CodeBreaker's Zig back end\nconst std = @import(\"std\");\n\n" + (zig_div_ ? zig_div_text() : std::string()) + globals + (globals.empty() ? "" : "\n") + code +
                                "pub fn main() void {\n" +
                                (coded ? "    const code = cb_main();\n    std.process.exit(@as(u8, @truncate(@as(u32, @bitCast(code)))));\n" : "    cb_main();\n") + "}\n";
                return {{"app.zig", t}};
            }
        }
        return {};
    }

private:
    std::span<ir::Node* const> units_;
    Dialect d_;
    std::string lang_ = "c";
    std::vector<const ir::MethodDecl*> methods_;
    std::vector<const ir::FieldDecl*> fields_;
    const ir::MethodDecl* main_ = nullptr;
    std::set<std::string> taken_;           // lower case names of the program's functions and variables
    std::string where_;
    // the function being written
    std::string out_;
    int depth_ = 1;
    std::map<std::string, std::string> names_;
    std::set<std::string> used_;
    std::vector<std::string> decls_;
    std::set<std::string> mutated_;
    std::set<std::string> ignored_;
    std::vector<std::pair<bool, bool>> loops_;   // (is a switch, a continue is allowed)
    std::string result_;
    ir::TypeP ret_;
    bool dummy_ = false;
    bool zig_div_ = false;
    mutable std::set<std::string> ada_arrays_;   // Ada: the element types that arrays were made of (each has an array type and an access type)
    int blocks_ = 0;
    static bool is_array(const ir::TypeP& t) { return t && std::holds_alternative<ir::ArrayType>(t->body); }
    // Fortran writes the shape after the name
    std::string vn(const ir::TypeP& t, const std::string& n) const { return fortran() && is_array(t) ? n + "(:)" : n; }
    std::vector<std::string> specs_;       // Ada: each subprogram's specification, as its body has it

    static std::string zig_div_text() {
        return "fn cb_div(a: anytype, b: @TypeOf(a)) @TypeOf(a) {\n"
               "    return if (b == -1) 0 -% a else @divTrunc(a, b);\n"
               "}\n"
               "fn cb_rem(a: anytype, b: @TypeOf(a)) @TypeOf(a) {\n"
               "    return if (b == -1) 0 else @rem(a, b);\n"
               "}\n\n";
    }
    bool fortran() const { return d_ == Dialect::Fortran; }
    bool ada() const { return d_ == Dialect::Ada; }
    bool zig() const { return d_ == Dialect::Zig; }

    void line(const std::string& s) {
        out_.append(static_cast<std::size_t>(depth_) * 4, ' ');
        out_ += s;
        out_ += '\n';
    }

    // ---- names
    bool reserved(const std::string& n) const {
        static const std::set<std::string> words = {
            // Fortran
            "program", "end", "function", "subroutine", "result", "value", "integer", "logical", "real", "character", "do", "while", "if", "then", "else", "select", "case", "default",
            "exit", "cycle", "return", "call", "contains", "module", "use", "implicit", "none", "intent", "mod", "iand", "ior", "ieor", "not", "merge", "write", "print", "int", "kind",
            "recursive", "stop", "goto", "continue", "true", "false", "and", "or", "eqv", "neqv", "len", "trim", "app", "cb_i", "cb_main", "parameter", "save", "data", "common",
            // Ada
            "abort", "abs", "abstract", "accept", "access", "aliased", "all", "array", "at", "begin", "body", "constant", "declare", "delay", "delta", "digits", "entry", "exception",
            "for", "generic", "in", "interface", "is", "limited", "loop", "new", "null", "of", "others", "out", "overriding", "package", "pragma", "private", "procedure", "protected",
            "raise", "range", "record", "rem", "renames", "requeue", "reverse", "separate", "some", "subtype", "synchronized", "tagged", "task", "terminate", "type", "until", "when",
            "with", "xor", "img", "text_io", "put_line", "put", "boolean", "string", "character", "long_long_integer", "unbounded_string", "to_unbounded_string", "to_string", "length", "element", "slice", "append", "short_integer", "short_short_integer", "ada", "command_line",
            // Zig
            "addrspace", "align", "allowzero", "anyframe", "anytype", "asm", "async", "await", "break", "callconv", "catch", "comptime", "defer", "enum", "errdefer", "error", "export",
            "extern", "fn", "inline", "linksection", "noalias", "nosuspend", "opaque", "orelse", "packed", "pub", "resume", "struct", "suspend", "switch", "test", "threadlocal", "try",
            "union", "unreachable", "usingnamespace", "var", "volatile", "std", "bool", "void", "main", "undefined", "i8", "i16", "i32", "i64", "u8", "u16", "u32", "u64", "usize", "isize"};
        return words.contains(text::lower(n));
    }
    std::string mangle(const std::string& n) const {
        std::string s = n;
        if (!s.empty() && s[0] == '_') s = "u" + s;
        const bool clash = reserved(s);
        if (!clash) return s;
        return ada() ? "u_" + s : s + "_";
    }
    std::string fn_name(const std::string& raw) const { return (raw == "main" || raw == "Main") && main_ != nullptr ? "cb_main" : mangle(raw); }
    std::string local(const std::string& n) {
        const auto it = names_.find(n);
        if (it != names_.end()) return it->second;
        std::string name = mangle(n);
        if (taken_.contains(text::lower(name))) name = ada() ? "u_" + name : name + "_";
        const std::string base = name;
        for (int i = 1; used_.contains(text::lower(name)); ++i) name = base + (ada() ? "_" : "_") + std::to_string(i);
        used_.insert(text::lower(name));
        names_[n] = name;
        return name;
    }

    // ---- the program's shape
    void gather(const ir::ClassDecl& c, bool& holder) {
        const std::string kind = c.kind.value_or("class");
        const std::string q = c.qname.value_or(c.name.value_or("X"));
        if (kind != "class") decline("the " + kind + " " + q + " has no form here (structs, interfaces and enumerations are not written)");
        if (!c.typeparams.empty() || !c.tparams.empty()) decline("the generic class " + q);
        const auto* e = class_type_of(c.extends);
        if (e != nullptr && e->name != "java.lang.Object" && e->name != "System.Object") decline("inheritance (" + q + ")");
        if (!c.implements.empty()) decline("the class " + q + " implements an interface");
        for (const ir::Node* m : c.members) {
            if (const auto* inner = ir::get<ir::ClassDecl>(m)) {
                gather(*inner, holder);
            } else if (const auto* md = ir::get<ir::MethodDecl>(m)) {
                const std::string k = md->kind.value_or("method");
                if (k == "ctor") {
                    if (!md->params.empty()) decline("a constructor with arguments (" + q + ")");
                    continue;
                }
                if (k != "method") decline("a " + k + " (" + q + "): not written");
                if (!md->sym || !md->sym->is_static) decline("the instance method " + q + "." + md->name.value_or("?") + ": the class is not written, only its static members");
                if (!md->tparams.empty() || !md->typeparams.empty() || md->sym->varargs) decline("a generic or variable-argument method (" + md->name.value_or("?") + ")");
                if (holder_name_.empty()) holder_name_ = q;
                if (holder_name_ != q) decline("static members in more than one class (" + q + ")");
                methods_.push_back(md);
            } else if (const auto* f = ir::get<ir::FieldDecl>(m)) {
                if (!f->sym->is_static) decline("the instance field " + q + "." + f->sym->name);
                if (holder_name_.empty()) holder_name_ = q;
                if (holder_name_ != q) decline("static members in more than one class (" + q + ")");
                fields_.push_back(f);
            } else if (ir::is<ir::Property>(m) || ir::is<ir::EnumConst>(m)) {
                decline("a property or enumeration constant (" + q + ")");
            }
        }
        holder = holder || !methods_.empty();
    }
    std::string holder_name_;

    void collect() {
        bool holder = false;
        for (ir::Node* node : units_)
            if (const auto* u = ir::get<ir::Unit>(node)) {
                lang_ = u->lang.value_or("c");
                for (ir::Node* t : u->types)
                    if (const auto* c = ir::get<ir::ClassDecl>(t)) gather(*c, holder);
            }
        if (!holder) decline("no static members to write as a module of functions");
        for (const ir::MethodDecl* m : methods_) {
            const std::string n = m->name.value_or("");
            if ((n == "main" || n == "Main") && m->params.size() <= 1) main_ = m;
        }
        if (main_ == nullptr) decline("no main function to start the program");
        for (const ir::MethodDecl* m : methods_) taken_.insert(text::lower(fn_name(m->name.value_or(""))));
        for (const ir::FieldDecl* f : fields_) taken_.insert(text::lower(mangle(f->sym->name)));
        std::set<std::string> seen;
        for (const std::string& t : taken_) (void)seen.insert(t);
    }

    // ---- types
    std::string ty(const ir::TypeP& t) const {
        if (!t) decline("a value of no type");
        if (const auto* p = prim_of(t)) {
            if (is_char_type(t, lang_)) return fortran() ? "integer(4)" : ada() ? "Integer" : "u16";   // (Fortran and Ada hold a character's code in an Integer: it is written as text only where the source's type says character)
            if (p->prim == ir::Prim::F32 || p->prim == ir::Prim::F64) decline("a floating-point number (" + where_ + ")");
            if (p->prim == ir::Prim::Bool) return fortran() ? "logical" : ada() ? "Boolean" : "bool";
            const int bits = bits_of(p->prim);
            if (bits == 0) decline("the type " + ir::to_text(*t) + " has no form here");
            if (is_unsigned(p->prim) && !zig()) decline("an unsigned integer (" + where_ + "): " + std::string(fortran() ? "Fortran" : "Ada") + " has none in this form");
            if (fortran()) return "integer(" + std::to_string(bits / 8) + ")";
            if (ada()) return bits == 8 ? "Short_Short_Integer" : bits == 16 ? "Short_Integer" : bits == 32 ? "Integer" : "Long_Long_Integer";
            return std::string(is_unsigned(p->prim) ? "u" : "i") + std::to_string(bits);
        }
        if (is_string(t)) return fortran() ? "character(len=:), allocatable" : ada() ? "Unbounded_String" : "[]const u8";
        if (const auto* arr = std::get_if<ir::ArrayType>(&t->body)) {
            if (arr->rank != 1 || arr->count) decline("a multi-dimensional or fixed-size array (" + where_ + ")");
            if (prim_of(arr->elem) == nullptr) decline("an array of objects, strings or arrays (" + where_ + ")");
            const std::string e = ty(arr->elem);
            if (fortran()) return e + ", pointer";
            if (ada()) {
                ada_arrays_.insert(e);
                return "Ref_" + e;
            }
            return "[]" + e;
        }
        if (class_type_of(t) != nullptr) decline("the type " + class_type_of(t)->name + " (" + where_ + ")");
        decline("the type " + ir::to_text(*t) + " has no form here");
    }
    std::string zero() const { return fortran() ? "0" : "0"; }

    // ---- expressions
    static bool pure(ir::Node* n) {
        if (n == nullptr) return true;
        if (ir::is<ir::Lit>(n) || ir::is<ir::Name>(n) || ir::is<ir::TypeName>(n)) return true;
        if (const auto* s = ir::get<ir::Select>(n)) return pure(s->obj);
        if (const auto* b = ir::get<ir::Binary>(n)) {
            if (b->op == "/" || b->op == "%") {   // (by a literal that is not zero: it cannot trap)
                const auto* d = ir::get<ir::Lit>(b->right);
                const auto* v = d != nullptr ? std::get_if<std::int64_t>(&d->value) : nullptr;
                if (v == nullptr || *v == 0 || *v == -1) return false;
            }
            return pure(b->left) && pure(b->right);
        }
        if (const auto* u = ir::get<ir::Unary>(n)) return u->op != "++" && u->op != "--" && pure(u->x);
        if (const auto* p = ir::get<ir::Paren>(n)) return pure(p->x);
        if (const auto* c = ir::get<ir::Cast>(n)) return pure(c->x);
        return false;
    }

    // a value the compiler can fold: literals, the library's limits, and operators over them
    static bool constant(ir::Node* n) {
        if (n == nullptr) return false;
        if (ir::is<ir::Lit>(n)) return true;
        if (const auto* s = ir::get<ir::Select>(n)) return ir::is<ir::TypeName>(s->obj) && s->sym && s->sym->is_static && (s->sym->owner.value_or("").starts_with("java.") || s->sym->owner.value_or("").starts_with("System."));
        if (const auto* p = ir::get<ir::Paren>(n)) return constant(p->x);
        if (const auto* u = ir::get<ir::Unary>(n)) return u->op != "++" && u->op != "--" && constant(u->x);
        if (const auto* b = ir::get<ir::Binary>(n)) return constant(b->left) && constant(b->right);
        if (const auto* c = ir::get<ir::Cast>(n)) return constant(c->x);
        return false;
    }

    Ex expr(ir::Node* n) {
        if (n == nullptr) decline("a missing expression");
        return ir::visit(*n, [&](const auto& k) -> Ex { return expr_of(n, k); });
    }
    template <class K> Ex expr_of(ir::Node* n, const K&) { decline(std::string(ir::kind_name(*n)) + " has no form here (" + where_ + ")"); }

    Ex expr_of(ir::Node* n, const ir::Lit& l) {
        if (const auto* b = std::get_if<bool>(&l.value)) return {fortran() ? (*b ? ".true." : ".false.") : ada() ? (*b ? "True" : "False") : (*b ? "true" : "false"), true};
        if (const auto* i = std::get_if<std::int64_t>(&l.value)) {
            const auto* p = prim_of(n->type);
            if (p != nullptr && (p->prim == ir::Prim::F32 || p->prim == ir::Prim::F64)) decline("a floating-point number (" + where_ + ")");
            if (is_char_type(n->type, lang_)) return {std::to_string(*i), true};
            if (*i < -2147483647 && !(p != nullptr && p->prim == ir::Prim::I64)) decline("the smallest 32-bit integer written as a literal (" + where_ + ")");
            if (*i == std::numeric_limits<std::int64_t>::min()) decline("the smallest 64-bit integer written as a literal (" + where_ + ")");
            std::string s = std::to_string(*i);
            if (fortran() && p != nullptr) s += "_" + std::to_string(std::max(1, bits_of(p->prim) / 8));
            return {*i < 0 ? (zig() ? s : "(" + s + ")") : s, !(*i < 0 && zig())};
        }
        if (const auto* u = std::get_if<std::uint64_t>(&l.value)) {
            if (!zig()) decline("an unsigned integer (" + where_ + ")");
            return {std::to_string(*u), true};
        }
        if (std::holds_alternative<double>(l.value)) decline("a floating-point number (" + where_ + ")");
        if (const auto* text = std::get_if<std::string>(&l.value)) {
            if (is_char_type(n->type, lang_)) {   // (a character written as text: its code)
                if (text->size() != 1 || static_cast<unsigned char>((*text)[0]) >= 0x80) decline("a character that is not ASCII (" + where_ + ")");
                return {std::to_string(static_cast<unsigned char>((*text)[0])), true};
            }
            std::vector<Piece> one(1);
            one[0].lit = true;
            one[0].text = *text;
            return string_value(one);
        }
        decline("a literal of a kind with no form here (" + where_ + ")");
    }
    Ex expr_of(ir::Node*, const ir::Paren& p) { return expr(p.x); }
    Ex expr_of(ir::Node*, const ir::Name& n) {
        if (n.sym->kind == ir::SymKind::Local || n.sym->kind == ir::SymKind::Param) {
            if (ignored_.contains(n.sym->name)) decline("the program's command-line arguments (" + where_ + ")");
            return {local(n.sym->name), true};
        }
        if (n.sym->kind == ir::SymKind::Field || n.sym->kind == ir::SymKind::Global) return {mangle(n.sym->name), true};
        decline("the name " + n.sym->name + " has no form here (" + where_ + ")");
    }
    Ex expr_of(ir::Node*, const ir::Select& s) {
        if (s.sym->owner.value_or("") == "System.String" && s.sym->name == "Length") return string_length(expr(s.obj));
        {
            static const std::map<std::pair<std::string, std::string>, std::pair<std::string, int>> limits = {   // (type, 1 maximum / 0 minimum) of the library's constants
                {{"java.lang.Integer", "MAX_VALUE"}, {"i32", 1}}, {{"java.lang.Integer", "MIN_VALUE"}, {"i32", 0}}, {{"java.lang.Long", "MAX_VALUE"}, {"i64", 1}},
                {{"java.lang.Long", "MIN_VALUE"}, {"i64", 0}}, {{"System.Int32", "MaxValue"}, {"i32", 1}}, {{"System.Int32", "MinValue"}, {"i32", 0}},
                {{"System.Int64", "MaxValue"}, {"i64", 1}}, {{"System.Int64", "MinValue"}, {"i64", 0}}};
            if (const auto it = limits.find({s.sym->owner.value_or(""), s.sym->name}); it != limits.end()) {
                const bool big = it->second.first == "i64", max = it->second.second == 1;
                const std::string v = big ? (max ? "9223372036854775807" : "9223372036854775808") : (max ? "2147483647" : "2147483648");
                if (zig()) return {"@as(" + it->second.first + ", std.math." + (max ? "maxInt(" : "minInt(") + it->second.first + "))", true};
                if (ada()) return {std::string(big ? "Long_Long_Integer'" : "Integer'") + (max ? "Last" : "First"), true};
                return {std::string(max ? "huge(0_" : "-huge(0_") + (big ? "8" : "4") + ")" + (max ? "" : " - 1_" + std::string(big ? "8" : "4")), max};
            }
        }
        if (ir::is<ir::TypeName>(s.obj) && s.sym->is_static) return {mangle(s.sym->name), true};
        decline("the member " + s.sym->name + " has no form here (" + where_ + ")");
    }
    Ex string_length(const Ex& o) const {
        if (zig()) return {"@as(i32, @intCast(" + o.at() + ".len))", true};
        if (ada()) return {"Length (" + o.code + ")", true};
        return {"len(" + o.code + ")", true};
    }
    Ex expr_of(ir::Node*, const ir::Index& i) {
        const auto* one = std::get_if<ir::Node*>(&i.index);
        if (one == nullptr || i.sym || !is_array(i.arr->type)) decline("an index of a kind with no form here (" + where_ + ")");
        const Ex a = expr(i.arr), k = expr(*one);
        if (zig()) return {a.at() + "[" + (ir::is<ir::Lit>(*one) ? k.code : "@as(usize, @intCast(" + k.code + "))") + "]", true};
        return {a.at() + "(" + k.code + ")", true};
    }
    Ex expr_of(ir::Node*, const ir::Length& l) {
        const Ex a = expr(l.arr);
        if (zig()) return {"@as(i32, @intCast(" + a.at() + ".len))", true};
        if (ada()) return {"Integer (" + a.at() + "'Length)", true};
        return {"size(" + a.code + ")", true};
    }
    // `new T[n]` and `new T[] {a, b}`: Fortran can only make one as the whole of an assignment (see make_array)
    Ex expr_of(ir::Node* n, const ir::NewArray& na) {
        if (na.dims.size() > 1 || prim_of(na.elem) == nullptr) decline("an array of several dimensions or of objects (" + where_ + ")");
        if (fortran()) {   // Fortran allocates in a statement: a temporary made just before the one that uses it
            const std::string tmp = "cb_a" + std::to_string(blocks_++);
            decls_.push_back(ty(ir::array_of(na.elem)) + " :: " + tmp + "(:)");
            make_array(tmp, na);
            return {tmp, true};
        }
        const std::string e = ty(na.elem);
        const bool boolean = prim_of(na.elem)->prim == ir::Prim::Bool;
        if (ada()) {
            if (na.init.empty() && !na.dims.empty()) return {"new Arr_" + e + "'(0 .. " + arith("-", expr(na.dims[0]), Ex{"1", true}, false).code + " => " + (boolean ? "False" : "0") + ")", true};
            std::string items;
            for (std::size_t k = 0; k < na.init.size(); ++k) items += (k ? ", " : "") + std::to_string(k) + " => " + coerce(expr(na.init[k]), na.init[k]->type, na.elem).code;
            if (na.init.empty()) return {"new Arr_" + e + "'(1 .. 0 => " + (boolean ? "False" : "0") + ")", true};
            return {"new Arr_" + e + "'(" + items + ")", true};
        }
        const std::string label = "blk" + std::to_string(blocks_++);
        std::string count = na.init.empty() ? "@as(usize, @intCast(" + expr(na.dims.at(0)).code + "))" : std::to_string(na.init.size());
        std::string body = label + ": { const t = std.heap.page_allocator.alloc(" + e + ", " + count + ") catch unreachable; ";
        if (na.init.empty()) body += std::string("@memset(t, ") + (boolean ? "false" : "0") + "); ";
        for (std::size_t k = 0; k < na.init.size(); ++k) body += "t[" + std::to_string(k) + "] = " + coerce(expr(na.init[k]), na.init[k]->type, na.elem).code + "; ";
        (void)n;
        return {body + "break :" + label + " t; }", true};
    }
    Ex expr_of(ir::Node*, const ir::Unary& u) {
        if (u.op == "++" || u.op == "--") decline("an increment whose value is used (" + where_ + ")");
        const Ex x = (u.op == "~" || u.op == "-") ? typed_literal(u.x, expr(u.x)) : expr(u.x);
        const auto* p = prim_of(u.x->type);
        const bool boolean = p != nullptr && p->prim == ir::Prim::Bool;
        if (u.op == "+") return x;
        if (u.op == "!" || (u.op == "~" && boolean)) return {fortran() ? ".not. " + x.at() : ada() ? "not " + x.at() : "!" + x.at(), false};
        if (u.op == "-") return {zig() ? "-%" + x.at() : "-" + x.at(), false};
        if (u.op == "~") {
            if (ada()) decline("a bitwise complement (" + where_ + "): Ada has it on modular types only");
            return {fortran() ? "not(" + x.code + ")" : "~" + x.at(), fortran()};
        }
        decline("the unary operator " + u.op + " (" + where_ + ")");
    }
    // `l op r` for the operands' type `boolean` or integer
    Ex arith(const std::string& op, const Ex& l, const Ex& r, bool boolean) {
        if (op == "&&" || op == "||") return {l.at() + (fortran() ? (op == "&&" ? " .and. " : " .or. ") : ada() ? (op == "&&" ? " and then " : " or else ") : (op == "&&" ? " and " : " or ")) + r.at(), false};
        if (op == "==" || op == "!=") {
            if (fortran() && boolean) return {l.at() + (op == "==" ? " .eqv. " : " .neqv. ") + r.at(), false};
            const std::string o = fortran() ? (op == "==" ? "==" : "/=") : ada() ? (op == "==" ? "=" : "/=") : op;
            return {l.at() + " " + o + " " + r.at(), false};
        }
        if (op == "<" || op == "<=" || op == ">" || op == ">=") return {l.at() + " " + op + " " + r.at(), false};
        if (op == "+" || op == "-" || op == "*") return {l.at() + " " + (zig() ? op + "%" : op) + " " + r.at(), false};
        if (op == "/") return zig() ? Ex{"@divTrunc(" + l.code + ", " + r.code + ")", true} : Ex{l.at() + " / " + r.at(), false};
        if (op == "%") return zig() ? Ex{"@rem(" + l.code + ", " + r.code + ")", true} : ada() ? Ex{l.at() + " rem " + r.at(), false} : Ex{"mod(" + l.code + ", " + r.code + ")", true};
        if (op == "&" || op == "|" || op == "^") {
            if (boolean) {
                if (zig()) decline("a bitwise operator on booleans (" + where_ + ")");
                const bool a = op == "&", o = op == "|";
                return {l.at() + (fortran() ? (a ? " .and. " : o ? " .or. " : " .neqv. ") : (a ? " and " : o ? " or " : " xor ")) + r.at(), false};
            }
            if (ada()) decline("a bitwise operator on integers (" + where_ + "): Ada has them on modular types only");
            if (fortran()) return {std::string(op == "&" ? "iand(" : op == "|" ? "ior(" : "ieor(") + l.code + ", " + r.code + ")", true};
            return {l.at() + " " + op + " " + r.at(), false};
        }
        decline("the operator " + op + " (" + where_ + ")");
    }
    // `x` (of type `from`) as the integer type `to`, where `to` is the wider: Ada and Zig do not widen by themselves
    Ex coerce(const Ex& x, const ir::TypeP& from, const ir::TypeP& to) {
        const auto* fp = prim_of(from);
        const auto* tp = prim_of(to);
        if (fp == nullptr || tp == nullptr || fortran()) return x;
        const bool as_int = ada() && is_char_type(from, lang_);   // (Ada holds a character's code in an Integer)
        const int fb = as_int ? 32 : bits_of(fp->prim), tb = bits_of(tp->prim);
        if (fb == 0 || tb == 0 || fb >= tb || (!as_int && is_unsigned(fp->prim) != is_unsigned(tp->prim))) return x;
        return ada() ? Ex{ty(to) + " (" + x.code + ")", true} : Ex{"@as(" + ty(to) + ", " + x.code + ")", true};
    }
    ir::TypeP wider(const ir::TypeP& a, const ir::TypeP& b) const {
        const auto* ap = prim_of(a);
        const auto* bp = prim_of(b);
        if (ap == nullptr || bp == nullptr) return a;
        return bits_of(bp->prim) > bits_of(ap->prim) ? b : a;
    }
    // Java and C# take a shift's count modulo the width. Zig: std.math.shl/shr (arithmetic for a signed value); Fortran: shiftl, shifta (arithmetic), shiftr (logical).
    // Zig evaluates arithmetic on two bare literals as comptime_int, which does not wrap and has no bit width: a literal that meets another is given its type.
    Ex typed_literal(ir::Node* n, Ex x) {
        const ir::Node* in = n;
        while (const auto* p = ir::get<ir::Paren>(in)) in = p->x;
        if (zig() && ir::is<ir::Lit>(in) && prim_of(n->type) != nullptr && bits_of(prim_of(n->type)->prim) != 0 && x.code.find("@as(") == std::string::npos) return {"@as(" + ty(n->type) + ", " + x.code + ")", true};
        return x;
    }
    Ex shift(const ir::Binary& b) {
        const auto* lp = prim_of(b.left->type);
        if (lp == nullptr || bits_of(lp->prim) == 0) decline("a shift of that type (" + where_ + ")");
        if (ada()) decline("a shift (" + where_ + "): Ada has them on modular types only");
        const int bits = bits_of(lp->prim) == 64 ? 64 : (bits_of(lp->prim) < 32 ? 32 : bits_of(lp->prim));
        if (bits_of(lp->prim) < 32) decline("a shift of a value narrower than 32 bits (" + where_ + ")");
        const int mask = bits - 1;
        const Ex x = typed_literal(b.left, expr(b.left));
        std::string c;
        if (const auto* l = ir::get<ir::Lit>(b.right); l != nullptr && std::holds_alternative<std::int64_t>(l->value)) c = std::to_string(std::get<std::int64_t>(l->value) & mask);
        else c = (fortran() ? "iand(" + expr(b.right).code + ", " + std::to_string(mask) + ")" : "(" + expr(b.right).at() + " & " + std::to_string(mask) + ")");
        const bool uns = is_unsigned(lp->prim);
        if (fortran()) {
            if (uns) decline("an unsigned shift (" + where_ + ")");
            const char* f = b.op == "<<" ? "shiftl" : b.op == ">>" ? "shifta" : "shiftr";
            return {std::string(f) + "(" + x.code + ", " + c + ")", true};
        }
        const std::string t = ty(b.left->type);
        if (b.op == "<<") return {"std.math.shl(" + t + ", " + x.code + ", " + c + ")", true};
        if (b.op == ">>" || uns) return {"std.math.shr(" + t + ", " + x.code + ", " + c + ")", true};
        const std::string u = "u" + t.substr(1);
        return {"@as(" + t + ", @bitCast(std.math.shr(" + u + ", @as(" + u + ", @bitCast(" + x.code + ")), " + c + ")))", true};
    }
    Ex expr_of(ir::Node* n, const ir::Binary& b) {
        if (b.sym) decline("an operator the program defines (" + where_ + ")");
        if (b.overflow && *b.overflow == ir::Overflow::Trap) decline("checked arithmetic (" + where_ + ")");
        if (b.lift != ir::Lift::None || b.coalesce) decline("a null-propagating operator (" + where_ + ")");
        if (b.op == "<<" || b.op == ">>" || b.op == ">>>") return shift(b);
        if (fortran() && (b.op == "+" || b.op == "-" || b.op == "*") && constant(b.left) && constant(b.right))
            decline("arithmetic on two constants (" + where_ + "): gfortran folds it in a wider type, so a result that wraps would not");
        if (is_string(b.left->type) || is_string(b.right->type)) {
            if (b.op == "+" && is_string(n->type)) {
                std::vector<Piece> ps;
                pieces(n, ps);
                return string_value(ps);
            }
            if ((b.op == "==" || b.op == "!=") && is_string(b.left->type) && is_string(b.right->type)) {
                const Ex l = expr(b.left), r = expr(b.right);
                const bool eq = b.op == "==";
                if (zig()) return {std::string(eq ? "" : "!") + "std.mem.eql(u8, " + l.code + ", " + r.code + ")", eq};
                return {l.at() + (fortran() ? (eq ? " == " : " /= ") : (eq ? " = " : " /= ")) + r.at(), false};
            }
            decline("a string operation with no form here (" + where_ + ")");
        }
        if ((b.op == "&&" || b.op == "||") && fortran() && !pure(b.right)) decline("a " + b.op + " whose right side has effects (" + where_ + "): Fortran does not short-circuit");
        const auto* lp = prim_of(b.left->type);
        const bool boolean = lp != nullptr && lp->prim == ir::Prim::Bool;
        if (class_type_of(b.left->type) != nullptr) decline("a comparison of objects (" + where_ + ")");
        if (zig() && (b.op == "/" || b.op == "%") && !boolean) {   // (the smallest value over -1 is the value itself in the sources; Zig's safety check panics)
            const auto* d = ir::get<ir::Lit>(b.right);
            const auto* v = d != nullptr ? std::get_if<std::int64_t>(&d->value) : nullptr;
            if (v == nullptr || *v == -1 || *v == 0) {
                zig_div_ = true;
                const ir::TypeP w = wider(b.left->type, b.right->type);
                return {std::string(b.op == "/" ? "cb_div(" : "cb_rem(") + coerce(expr(b.left), b.left->type, w).code + ", " + coerce(expr(b.right), b.right->type, w).code + ")", true};
            }
        }
        const bool compare = b.op == "==" || b.op == "!=" || b.op == "<" || b.op == "<=" || b.op == ">" || b.op == ">=" || b.op == "+" || b.op == "-" || b.op == "*" || b.op == "/" || b.op == "%" || b.op == "&" || b.op == "|" || b.op == "^";
        if (compare && !boolean) {
            const ir::TypeP w = wider(b.left->type, b.right->type);
            Ex l = expr(b.left), r = expr(b.right);
            const auto bare = [](const ir::Node* n) {
                while (const auto* p = ir::get<ir::Paren>(n)) n = p->x;
                return ir::is<ir::Lit>(n);
            };
            if (bare(b.left) && bare(b.right)) l = typed_literal(b.left, l);   // (two literals: comptime_int would not wrap)
            return arith(b.op, coerce(l, b.left->type, w), coerce(r, b.right->type, w), boolean);
        }
        return arith(b.op, expr(b.left), expr(b.right), boolean);
    }
    Ex expr_of(ir::Node*, const ir::Cond& c) {
        if (fortran()) {
            if (!pure(c.then) || !pure(c.orelse)) decline("a conditional expression with effects in its branches (" + where_ + "): merge() evaluates both");
            return {"merge(" + expr(c.then).code + ", " + expr(c.orelse).code + ", " + expr(c.cond).code + ")", true};
        }
        if (ada()) return {"(if " + expr(c.cond).code + " then " + expr(c.then).code + " else " + expr(c.orelse).code + ")", true};
        return {"(if (" + expr(c.cond).code + ") " + expr(c.then).code + " else " + expr(c.orelse).code + ")", true};
    }
    Ex expr_of(ir::Node* n, const ir::Cast& c) {
        const auto* tp = prim_of(n->type);
        const auto* fp = prim_of(c.x->type);
        if (tp == nullptr || fp == nullptr) decline("a conversion with no form here (" + where_ + ")");
        if (tp->prim == fp->prim) return expr(c.x);
        const int tb = bits_of(tp->prim), fb = bits_of(fp->prim);
        if (tb == 0 || fb == 0) decline("a conversion between booleans and integers (" + where_ + ")");
        if (const auto* l = ir::get<ir::Lit>(c.x); l != nullptr && std::holds_alternative<std::int64_t>(l->value)) {   // (a constant converts when written)
            std::int64_t v = std::get<std::int64_t>(l->value);
            if (tb < 64) {
                const std::uint64_t m = (std::uint64_t{1} << tb) - 1;
                std::uint64_t u = static_cast<std::uint64_t>(v) & m;
                if (!is_unsigned(tp->prim) && (u >> (tb - 1)) != 0) v = static_cast<std::int64_t>(u) - static_cast<std::int64_t>(std::uint64_t{1} << tb);
                else v = static_cast<std::int64_t>(u);
            }
            if (!is_unsigned(tp->prim) || v >= 0) {
                if (v == std::numeric_limits<std::int64_t>::min()) decline("the smallest 64-bit integer written as a literal (" + where_ + ")");
                const std::string t = std::to_string(v);
                if (fortran()) return {v < 0 ? "(" + t + "_" + std::to_string(tb / 8) + ")" : t + "_" + std::to_string(tb / 8), true};
                return {zig() ? (v < 0 ? "@as(" + ty(n->type) + ", " + t + ")" : "@as(" + ty(n->type) + ", " + t + ")") : (v < 0 ? "(" + t + ")" : t), true};
            }
        }
        const Ex x = typed_literal(c.x, expr(c.x));
        const std::string to = ty(n->type);
        const bool widening = tb > fb && (is_unsigned(tp->prim) == is_unsigned(fp->prim) || (!is_unsigned(tp->prim) && is_unsigned(fp->prim)));
        if (widening) return fortran() ? Ex{"int(" + x.code + ", " + std::to_string(tb / 8) + ")", true} : ada() ? Ex{to + " (" + x.code + ")", true} : Ex{"@as(" + to + ", " + x.code + ")", true};
        if (!zig()) decline("a narrowing or sign-changing conversion (" + where_ + "): " + std::string(fortran() ? "Fortran" : "Ada") + " does not wrap it");
        if (tb == fb) return {"@as(" + to + ", @bitCast(" + x.code + "))", true};
        if (is_unsigned(tp->prim) == is_unsigned(fp->prim)) return {"@as(" + to + ", @truncate(" + x.code + "))", true};
        if (tb > fb) {   // signed to a wider unsigned: sign-extend, then reinterpret
            const std::string wide = std::string(is_unsigned(fp->prim) ? "u" : "i") + std::to_string(tb);
            return {"@as(" + to + ", @bitCast(@as(" + wide + ", " + x.code + ")))", true};
        }
        {   // (reinterpret at the source's width in the target's signedness, then truncate)
            const std::string via = std::string(is_unsigned(tp->prim) ? "u" : "i") + std::to_string(fb);
            return {"@as(" + to + ", @truncate(@as(" + via + ", @bitCast(" + x.code + "))))", true};
        }
    }
    Ex expr_of(ir::Node*, const ir::Call& c) {
        if (!c.sym) decline("a call with no symbol");
        const std::string owner = c.sym->owner.value_or(""), name = c.sym->name;
        if (owner == "java.io.PrintStream" || owner == "System.Console") decline("a write used as a value (" + where_ + ")");
        if ((owner == "java.lang.String" || owner == "System.String") && c.target != nullptr) {
            const Ex o = expr(c.target);
            if (name == "length") return string_length(o);
            if (name == "equals" || name == "Equals") {
                const Ex r = expr(c.args.at(0));
                if (zig()) return {"std.mem.eql(u8, " + o.code + ", " + r.code + ")", true};
                return {"(" + o.at() + (fortran() ? " == " : " = ") + r.at() + ")", true};
            }
        }
        if (owner.starts_with("System.") || owner.starts_with("java.")) decline("the library member " + owner + "." + name + " has no form here (" + where_ + ")");
        if (c.target != nullptr && !ir::is<ir::TypeName>(c.target)) decline("a call on an object (" + where_ + ")");
        std::string args;
        for (std::size_t i = 0; i < c.args.size(); ++i) args += (i ? ", " : "") + expr(c.args[i]).code;
        if (ada() && c.args.empty()) return {fn_name(name), true};
        return {fn_name(name) + "(" + args + ")", true};
    }

    // ---- text
    struct Piece {
        bool lit = false;
        std::string text;
        Ex ex;
        bool boolean = false;
        bool wide = false;
        bool chr = false;   // a character: its code is written as the character
        bool str = false;   // a string value (a variable, a call), not a literal
    };
    void pieces(ir::Node* n, std::vector<Piece>& out) {
        if (const auto* p = ir::get<ir::Paren>(n)) return pieces(p->x, out);
        if (const auto* c = ir::get<ir::Concat>(n)) {
            for (ir::Node* x : c->parts) pieces(x, out);
            return;
        }
        if (const auto* b = ir::get<ir::Binary>(n); b != nullptr && b->op == "+" && is_string(n->type)) {
            pieces(b->left, out);
            pieces(b->right, out);
            return;
        }
        if (const auto* l = ir::get<ir::Lit>(n); l != nullptr && std::holds_alternative<std::string>(l->value)) {
            Piece p;
            p.lit = true;
            p.text = std::get<std::string>(l->value);
            for (const unsigned char ch : p.text)
                if (ch >= 0x80) decline("text that is not ASCII (" + where_ + ")");
            out.push_back(p);
            return;
        }
        if (is_string(n->type)) {
            Piece sp;
            sp.str = true;
            sp.ex = expr(n);
            out.push_back(sp);
            return;
        }
        const auto* pr = prim_of(n->type);
        if (pr == nullptr) decline("a value of that type in text (" + where_ + ")");
        if (pr->prim == ir::Prim::F32 || pr->prim == ir::Prim::F64) decline("a floating-point number in text (" + where_ + ")");
        const bool chr = is_char_type(n->type, lang_);
        if (is_unsigned(pr->prim) && !zig() && !chr) decline("an unsigned integer (" + where_ + ")");
        Piece p;
        p.chr = chr;
        p.ex = expr(n);
        p.boolean = pr->prim == ir::Prim::Bool;
        p.wide = bits_of(pr->prim) == 64;
        p.text = ty(n->type);
        out.push_back(p);
    }
    std::string quoted(const std::string& s, char q) const {   // a literal as one or more quoted runs joined with the dialect's control-character form
        std::string out, run;
        const std::string cat = fortran() ? " // " : " & ";
        const auto flush = [&] {
            if (!run.empty()) out += (out.empty() ? "" : cat) + std::string(1, q) + run + std::string(1, q);
            run.clear();
        };
        for (const unsigned char c : s) {
            if (c == static_cast<unsigned char>(q)) run += std::string(2, q);
            else if (c >= 0x20 && c != 0x7f) run += static_cast<char>(c);
            else {
                flush();
                out += (out.empty() ? "" : cat) + (fortran() ? "achar(" + std::to_string(c) + ")" : "Character'Val (" + std::to_string(c) + ")");
            }
        }
        flush();
        return out.empty() ? std::string(2, q) : out;
    }
    std::string print_text(const std::vector<Piece>& ps, bool newline) {
        if (fortran()) {
            std::string t;
            for (const Piece& p : ps) {
                std::string item;
                if (p.lit) item = quoted(p.text, '\'');
                else if (p.str) item = p.ex.code;
                else if (p.chr) item = "achar(" + p.ex.code + ")";
                else if (p.boolean) item = lang_ == "csharp" ? "trim(merge('True ', 'False', " + p.ex.code + "))" : "trim(merge('true ', 'false', " + p.ex.code + "))";
                else item = "cb_i(int(" + p.ex.code + ", 8))";
                t += (t.empty() ? "" : " // ") + item;
            }
            if (t.empty()) t = "''";
            return std::string("write(*, '(A)'") + (newline ? "" : ", advance='no'") + ") " + t;
        }
        if (ada()) {
            std::string t;
            for (const Piece& p : ps) {
                std::string item;
                if (p.lit) item = quoted(p.text, '"');
                else if (p.str) item = "To_String (" + p.ex.code + ")";
                else if (p.chr) item = "Character'Val (" + p.ex.code + ")";
                else if (p.boolean) item = std::string("(if ") + p.ex.code + (lang_ == "csharp" ? " then \"True\" else \"False\")" : " then \"true\" else \"false\")");
                else item = "Img (Long_Long_Integer (" + p.ex.code + "))";
                t += (t.empty() ? "" : " & ") + item;
            }
            if (t.empty()) t = "\"\"";
            return std::string("Ada.Text_IO.") + (newline ? "Put_Line" : "Put") + " (" + t + ")";
        }
        std::string fmt, args;
        for (const Piece& p : ps) {
            if (p.lit) {
                for (const unsigned char c : p.text) {
                    if (c == '{') fmt += "{{";
                    else if (c == '}') fmt += "}}";
                    else if (c == '"') fmt += "\\\"";
                    else if (c == '\\') fmt += "\\\\";
                    else if (c == '\n') fmt += "\\n";
                    else if (c == '\r') fmt += "\\r";
                    else if (c == '\t') fmt += "\\t";
                    else if (c >= 0x20 && c != 0x7f) fmt += static_cast<char>(c);
                    else fmt += std::format("\\x{:02x}", c);
                }
            } else if (p.str) {
                fmt += "{s}";
                args += (args.empty() ? "" : ", ") + p.ex.code;
            } else if (p.chr) {
                fmt += "{u}";
                args += (args.empty() ? "" : ", ") + std::string("@as(u21, ") + p.ex.code + ")";
            } else if (p.boolean) {
                fmt += "{s}";
                args += (args.empty() ? "" : ", ") + std::string("if (") + p.ex.code + (lang_ == "csharp" ? ") \"True\" else \"False\"" : ") \"true\" else \"false\"");
            } else {
                fmt += "{d}";
                args += (args.empty() ? "" : ", ") + p.ex.code;
            }
        }
        if (newline) fmt += "\\n";
        return "std.debug.print(\"" + fmt + "\", .{" + args + "});";
    }
    // The pieces as one string value: Fortran joins with //, Ada makes an Unbounded_String, Zig formats into an allocation.
    Ex string_value(const std::vector<Piece>& ps) {
        if (fortran()) {
            std::string t;
            for (const Piece& p : ps) {
                std::string item;
                if (p.lit) item = quoted(p.text, '\'');
                else if (p.str) item = p.ex.code;
                else if (p.chr) item = "achar(" + p.ex.code + ")";
                else if (p.boolean) item = lang_ == "csharp" ? "trim(merge('True ', 'False', " + p.ex.code + "))" : "trim(merge('true ', 'false', " + p.ex.code + "))";
                else item = "cb_i(int(" + p.ex.code + ", 8))";
                t += (t.empty() ? "" : " // ") + item;
            }
            return {t.empty() ? "''" : t, ps.size() == 1};
        }
        if (ada()) {
            std::string t;
            for (const Piece& p : ps) {
                std::string item;
                if (p.lit) item = "To_Unbounded_String (" + quoted(p.text, '"') + ")";
                else if (p.str) item = p.ex.code;
                else if (p.chr) item = "To_Unbounded_String (String'(1 => Character'Val (" + p.ex.code + ")))";
                else if (p.boolean) item = std::string("To_Unbounded_String (if ") + p.ex.code + (lang_ == "csharp" ? " then \"True\" else \"False\")" : " then \"true\" else \"false\")");
                else item = "To_Unbounded_String (Img (Long_Long_Integer (" + p.ex.code + ")))";
                t += (t.empty() ? "" : " & ") + item;
            }
            return {t.empty() ? "Null_Unbounded_String" : t, ps.size() == 1};
        }
        std::string text = print_text(ps, false);   // std.debug.print("fmt", .{args});
        const std::size_t open = text.find('"'), close = text.rfind("\", .{");
        const std::string fmt = text.substr(open, close - open + 1);
        std::string args = text.substr(close + 5);
        args = args.substr(0, args.rfind("});"));
        return {"(std.fmt.allocPrint(std.heap.page_allocator, " + fmt + ", .{" + args + "}) catch unreachable)", true};
    }
    Ex expr_of(ir::Node* n, const ir::Concat&) {
        std::vector<Piece> ps;
        pieces(n, ps);
        return string_value(ps);
    }
    bool print_call(ir::Node* x) {
        const auto* c = ir::get<ir::Call>(x);
        if (c == nullptr || !c->sym) return false;
        const std::string owner = c->sym->owner.value_or(""), name = c->sym->name;
        const bool j = owner == "java.io.PrintStream" && (name == "println" || name == "print");
        const bool s = owner == "System.Console" && (name == "WriteLine" || name == "Write");
        if (!j && !s) return false;
        if (c->args.size() > 1) decline("a formatted write (" + where_ + ")");
        std::vector<Piece> ps;
        if (!c->args.empty()) pieces(c->args[0], ps);
        const std::string t = print_text(ps, name == "println" || name == "WriteLine");
        line(zig() ? t : t + (ada() ? ";" : ""));
        return true;
    }

    // ---- statements
    std::string assign_text(const ir::Assign& a) {
        if (a.sym) decline("an operator the program defines (" + where_ + ")");
        if (a.overflow && *a.overflow == ir::Overflow::Trap) decline("checked arithmetic (" + where_ + ")");
        if (!ir::is<ir::Name>(a.target) && !ir::is<ir::Select>(a.target) && !ir::is<ir::Index>(a.target)) decline("an assignment to something that is not a variable (" + where_ + ")");
        if (is_string(a.target->type)) {
            if (a.op && *a.op != "+") decline("a string operator (" + where_ + ")");
            const Ex target = expr(a.target);
            Ex value;
            if (a.op) {
                std::vector<Piece> ps(1);
                ps[0].str = true;
                ps[0].ex = target;
                pieces(a.value, ps);
                value = string_value(ps);
            } else {
                value = expr(a.value);
            }
            return target.code + (zig() || fortran() ? " = " : " := ") + value.code + ";";
        }
        if (is_array(a.target->type) && fortran()) return expr(a.target).code + " => " + expr(a.value).code;
        const Ex target = expr(a.target);
        Ex value = expr(a.value);
        if (a.op) {
            const std::string op = *a.op;
            if (op == "<<" || op == ">>" || op == ">>>") decline("a shift (" + where_ + ")");
            const auto* tp = prim_of(a.target->type);
            const bool bl = tp != nullptr && tp->prim == ir::Prim::Bool;
            value = bl ? arith(op, target, value, true) : arith(op, target, coerce(value, a.value->type, a.target->type), false);
        } else {
            value = coerce(value, a.value->type, a.target->type);
        }
        return target.code + (zig() ? " = " : fortran() ? " = " : " := ") + value.code + ";";
    }
    std::string stmt_end(const std::string& s) const { return fortran() ? (s.empty() || s.back() != ';' ? s : s.substr(0, s.size() - 1)) : s; }
    void emit(const std::string& s) { line(stmt_end(s)); }

    void stmt(ir::Node* s) {
        if (s == nullptr) return;
        ir::visit(*s, [&](const auto& k) { stmt_of(s, k); });
    }
    template <class K> void stmt_of(ir::Node* n, const K&) { decline(std::string(ir::kind_name(*n)) + " has no form here (" + where_ + ")"); }
    void suite(const ir::Suite& su) {
        if (const auto* one = std::get_if<ir::Node*>(&su)) {
            if (*one != nullptr) stmt(*one);
        } else {
            for (ir::Node* x : std::get<std::vector<ir::Node*>>(su)) stmt(x);
        }
    }
    void body(const ir::Suite& su) {
        ++depth_;
        const std::size_t before = out_.size();
        suite(su);
        if (ada() && out_.size() == before) line("null;");
        --depth_;
    }
    void stmt_of(ir::Node*, const ir::Block& b) {
        for (ir::Node* x : b.stmts) stmt(x);
    }
    void stmt_of(ir::Node*, const ir::Empty&) {}
    void stmt_of(ir::Node*, const ir::Comment&) {}
    void stmt_of(ir::Node*, const ir::Local& l) {
        const std::string n = local(l.sym->name);
        const ir::TypeP type = l.type ? l.type : l.sym->type;
        const std::string t = ty(type);
        if (fortran() && is_array(type)) {
            const std::string decl = t + " :: " + vn(type, n);
            if (std::find(decls_.begin(), decls_.end(), decl) == decls_.end()) decls_.push_back(decl);
            if (const auto* na = l.init != nullptr ? ir::get<ir::NewArray>(l.init) : nullptr) make_array(n, *na);
            else if (l.init != nullptr) line(n + " => " + expr(l.init).code);
            return;
        }
        const std::string init = l.init != nullptr ? coerce(expr(l.init), l.init->type, type).code : "";
        if (zig()) {
            line("var " + n + ": " + t + " = " + (l.init != nullptr ? init : is_string(type) ? "\"\"" : is_array(type) ? "undefined" : prim_of(type)->prim == ir::Prim::Bool ? "false" : "0") + ";");
            line("_ = &" + n + ";");
            return;
        }
        const std::string decl = fortran() ? t + " :: " + n : n + " : " + t;
        if (std::find(decls_.begin(), decls_.end(), decl) == decls_.end()) decls_.push_back(decl);
        if (l.init != nullptr) line(n + (fortran() ? " = " : " := ") + init + (fortran() ? "" : ";"));
    }
    // Fortran: `allocate(a(0:n-1))` then the values, for `a = new T[n]` or `a = new T[] {...}`
    void make_array(const std::string& target, const ir::NewArray& na) {
        if (na.dims.size() > 1 || prim_of(na.elem) == nullptr) decline("an array of several dimensions or of objects (" + where_ + ")");
        const bool boolean = prim_of(na.elem)->prim == ir::Prim::Bool;
        if (na.init.empty()) {
            line("allocate(" + target + "(0:" + arith("-", expr(na.dims.at(0)), Ex{"1", true}, false).code + "))");
            line(target + " = " + (boolean ? ".false." : "0"));
            return;
        }
        line("allocate(" + target + "(0:" + std::to_string(na.init.size() - 1) + "))");
        for (std::size_t k = 0; k < na.init.size(); ++k) line(target + "(" + std::to_string(k) + ") = " + coerce(expr(na.init[k]), na.init[k]->type, na.elem).code);
    }
    void stmt_of(ir::Node*, const ir::ForEach& f) {
        const auto* v = ir::get<ir::Local>(f.var);
        if (v == nullptr || !is_array(f.iterable->type)) decline("a for-each over something that is not an array (" + where_ + ")");
        const std::string n = local(v->sym->name);
        const ir::TypeP et = v->type ? v->type : v->sym->type;
        const Ex a = expr(f.iterable);
        if (zig()) {
            line("for (" + a.code + ") |" + n + "| {");
            loops_.push_back({false, true});
            body(f.body);
            loops_.pop_back();
            line("}");
            return;
        }
        if (ada()) {
            line("for " + n + " of " + a.at() + ".all loop");
            loops_.push_back({false, false});
            body(f.body);
            loops_.pop_back();
            line("end loop;");
            return;
        }
        const std::string k = "cb_k" + std::to_string(blocks_++);
        decls_.push_back("integer(4) :: " + k);
        const std::string decl = ty(et) + " :: " + n;
        if (std::find(decls_.begin(), decls_.end(), decl) == decls_.end()) decls_.push_back(decl);
        line("do " + k + " = lbound(" + a.code + ", 1), ubound(" + a.code + ", 1)");
        ++depth_;
        line(n + " = " + a.code + "(" + k + ")");
        --depth_;
        loops_.push_back({false, true});
        body(f.body);
        loops_.pop_back();
        line("end do");
    }
    void stmt_of(ir::Node*, const ir::ExprStmt& e) {
        ir::Node* x = e.expr;
        if (const auto* a = ir::get<ir::Assign>(x); a != nullptr && fortran() && !a->op)
            if (const auto* na = ir::get<ir::NewArray>(a->value)) {
                make_array(expr(a->target).code, *na);
                return;
            }
        if (const auto* a = ir::get<ir::Assign>(x)) {
            emit(assign_text(*a));
            return;
        }
        if (const auto* u = ir::get<ir::Unary>(x); u != nullptr && (u->op == "++" || u->op == "--")) {
            const Ex t = expr(u->x);
            const std::string v = arith(u->op == "++" ? "+" : "-", t, Ex{"1", true}, false).code;
            emit(t.code + (fortran() ? " = " : zig() ? " = " : " := ") + v + (fortran() ? "" : ";"));
            return;
        }
        if (print_call(x)) return;
        if (ir::is<ir::Call>(x)) {
            const std::string c = expr(x).code;
            if (is_void(x->type)) {
                emit(fortran() ? "call " + c : c + ";");
            } else if (zig()) {
                line("_ = " + c + ";");
            } else {
                dummy_ = true;
                decls_.push_back(fortran() ? ty(x->type) + " :: cb_unused" : "Cb_Unused : " + ty(x->type));
                line(std::string("cb_unused ") + (fortran() ? "= " : ":= ") + c + (fortran() ? "" : ";"));
            }
            return;
        }
        decline(std::string(ir::kind_name(*x)) + " as a statement has no form here (" + where_ + ")");
    }
    void stmt_of(ir::Node*, const ir::If& i) {
        const std::string c = expr(i.cond).code;
        line(fortran() ? "if (" + c + ") then" : ada() ? "if " + c + " then" : "if (" + c + ") {");
        body(i.then);
        const bool has_else = std::holds_alternative<ir::Node*>(i.orelse) ? std::get<ir::Node*>(i.orelse) != nullptr : !std::get<std::vector<ir::Node*>>(i.orelse).empty();
        if (has_else) {
            line(zig() ? "} else {" : "else");
            body(i.orelse);
        }
        line(fortran() ? "end if" : ada() ? "end if;" : "}");
    }
    static bool has_continue(const ir::Suite& su) {
        std::vector<ir::Node*> roots;
        if (const auto* one = std::get_if<ir::Node*>(&su)) roots.push_back(*one);
        else roots = std::get<std::vector<ir::Node*>>(su);
        for (ir::Node* r : roots)
            if (r != nullptr)
                for (ir::Node* n : ir::walk(r))
                    if (ir::is<ir::Continue>(n)) return true;
        return false;
    }
    void loop_open(const std::string& cond, const std::string& update_zig) {
        if (fortran()) line("do while (" + cond + ")");
        else if (ada()) line("while " + cond + " loop");
        else line("while (" + cond + ")" + (update_zig.empty() ? "" : " : (" + update_zig + ")") + " {");
    }
    void loop_close() { line(fortran() ? "end do" : ada() ? "end loop;" : "}"); }
    void stmt_of(ir::Node*, const ir::While& w) {
        loop_open(expr(w.cond).code, "");
        loops_.push_back({false, !ada()});
        body(w.body);
        loops_.pop_back();
        loop_close();
    }
    void stmt_of(ir::Node*, const ir::DoWhile& w) {
        line(fortran() ? "do" : ada() ? "loop" : "while (true) {");
        loops_.push_back({false, false});
        body(w.body);
        loops_.pop_back();
        ++depth_;
        const std::string c = expr(w.cond).code;
        line(fortran() ? "if (.not. (" + c + ")) exit" : ada() ? "exit when not (" + c + ");" : "if (!(" + c + ")) break;");
        --depth_;
        loop_close();
    }
    void stmt_of(ir::Node*, const ir::For& f) {
        if (zig()) {
            line("{");
            ++depth_;
        }
        for (ir::Node* i : f.init) {
            if (ir::is<ir::Local>(i)) stmt(i);
            else {
                ir::ExprStmt es{i};
                stmt_of(nullptr, es);
            }
        }
        const std::string cond = f.cond ? expr(f.cond).code : (fortran() ? ".true." : ada() ? "True" : "true");
        std::string update_zig;
        const std::size_t before_updates = out_.size();
        if (zig()) {
            if (f.update.size() > 1) decline("a for loop with several updates (" + where_ + ")");
            if (f.update.size() == 1) {
                if (const auto* a = ir::get<ir::Assign>(f.update[0])) {
                    update_zig = assign_text(*a);
                    update_zig.pop_back();
                } else if (const auto* u = ir::get<ir::Unary>(f.update[0]); u != nullptr && (u->op == "++" || u->op == "--")) {
                    const Ex t = expr(u->x);
                    update_zig = t.code + " = " + arith(u->op == "++" ? "+" : "-", t, Ex{"1", true}, false).code;
                } else {
                    decline("a for loop update of that kind (" + where_ + ")");
                }
            }
        }
        (void)before_updates;
        loop_open(cond, update_zig);
        const bool cont = has_continue(f.body);
        if (cont && !zig()) decline("a loop that continues (" + where_ + "): the update would be skipped");
        loops_.push_back({false, true});
        body(f.body);
        if (!zig()) {
            ++depth_;
            for (ir::Node* u : f.update) {
                ir::ExprStmt es{u};
                stmt_of(nullptr, es);
            }
            --depth_;
        }
        loops_.pop_back();
        loop_close();
        if (zig()) {
            --depth_;
            line("}");
        }
    }
    void stmt_of(ir::Node*, const ir::Break& b) {
        if (b.label || b.value != nullptr) decline("a labelled break (" + where_ + ")");
        if (loops_.empty() || loops_.back().first) decline("a break that leaves a switch early (" + where_ + ")");
        line(fortran() ? "exit" : ada() ? "exit;" : "break;");
    }
    void stmt_of(ir::Node*, const ir::Continue& c) {
        if (c.label) decline("a labelled continue (" + where_ + ")");
        for (auto it = loops_.rbegin(); it != loops_.rend(); ++it) {
            if (it->first) continue;
            if (!it->second) decline("a continue (" + where_ + "): the loop cannot say it here");
            line(fortran() ? "cycle" : "continue;");
            return;
        }
        decline("a continue outside a loop (" + where_ + ")");
    }
    void stmt_of(ir::Node*, const ir::Return& r) {
        if (r.expr == nullptr) {
            line(fortran() ? "return" : "return;");
            return;
        }
        if (fortran()) {
            if (const auto* c = ir::get<ir::Cond>(r.expr)) {   // merge() evaluates both branches: a conditional return is an if
                line("if (" + expr(c->cond).code + ") then");
                line("    r_ = " + expr(c->then).code);
                line("    return");
                line("end if");
                line("r_ = " + expr(c->orelse).code);
                line("return");
                return;
            }
        }
        if (fortran()) {   // `return a || b` and `return a && b` where b has effects: Fortran evaluates both operands, so the first decides in an if
            const ir::Node* in = r.expr;
            while (const auto* pp = ir::get<ir::Paren>(in)) in = pp->x;
            if (const auto* b = ir::get<ir::Binary>(in); b != nullptr && (b->op == "&&" || b->op == "||") && !b->sym && !pure(b->right)) {
                const bool is_or = b->op == "||";
                line("if (" + std::string(is_or ? "" : ".not. ") + expr(b->left).at() + ") then");
                line(std::string("    r_ = ") + (is_or ? ".true." : ".false."));
                line("    return");
                line("end if");
                line("r_ = " + expr(b->right).code);
                line("return");
                return;
            }
        }
        const std::string v = coerce(expr(r.expr), r.expr->type, ret_).code;
        if (fortran()) {
            line(is_array(ret_) ? "r_ => " + v : "r_ = " + v);
            line("return");
        } else {
            line("return " + v + ";");
        }
    }
    void stmt_of(ir::Node*, const ir::Goto&) { decline("a goto (" + where_ + "): the labels are not written"); }
    void stmt_of(ir::Node*, const ir::Labeled&) { decline("a label (" + where_ + ")"); }
    static bool ends(const ir::Node* s) {
        if (s == nullptr) return false;
        if (ir::is<ir::Return>(s) || ir::is<ir::Goto>(s) || ir::is<ir::Continue>(s)) return true;
        if (const auto* b = ir::get<ir::Block>(s)) return !b->stmts.empty() && ends(b->stmts.back());
        return false;
    }
    void stmt_of(ir::Node*, const ir::Switch& sw) {
        const auto* sp = prim_of(sw.expr->type);
        if (sp == nullptr || bits_of(sp->prim) == 0) decline("a switch on something that is not an integer (" + where_ + ")");
        if (sw.lifted) decline("a switch over a nullable (" + where_ + ")");
        const std::string e = expr(sw.expr).code;
        line(fortran() ? "select case (" + e + ")" : ada() ? "case " + e + " is" : "switch (" + e + ") {");
        loops_.push_back({true, false});
        std::vector<std::string> labels;
        bool pending_default = false, has_default = false;
        for (std::size_t ci = 0; ci < sw.cases.size(); ++ci) {
            const auto* c = ir::get<ir::Case>(sw.cases[ci]);
            for (ir::Node* l : c->labels) labels.push_back(expr(l).code);
            for (const auto& [lo, hi] : c->ranges)
                labels.push_back(fortran() ? std::to_string(lo) + ":" + std::to_string(hi) : ada() ? std::to_string(lo) + " .. " + std::to_string(hi) : std::to_string(lo) + "..." + std::to_string(hi));
            if (c->is_default) pending_default = true;
            std::vector<ir::Node*> stmts = c->body;
            if (stmts.empty()) continue;
            bool dropped = false;
            if (const auto* b = ir::get<ir::Break>(stmts.back()); b != nullptr && !b->label) {
                stmts.pop_back();
                dropped = true;
            }
            if (!dropped && !ends(stmts.empty() ? nullptr : stmts.back()) && ci + 1 != sw.cases.size()) decline("a switch whose case falls through (" + where_ + ")");
            if (pending_default) {
                if (!labels.empty()) decline("a default shared with other cases (" + where_ + ")");
                line(fortran() ? "case default" : ada() ? "when others =>" : "else => {");
                has_default = true;
            } else {
                const std::string j = text::join(labels, ada() ? " | " : ", ");
                line(fortran() ? "case (" + j + ")" : ada() ? "when " + j + " =>" : j + " => {");
            }
            ++depth_;
            const std::size_t before = out_.size();
            for (ir::Node* x : stmts) stmt(x);
            if (ada() && out_.size() == before) line("null;");
            --depth_;
            if (zig()) line("},");
            labels.clear();
            pending_default = false;
        }
        loops_.pop_back();
        if (!has_default) {
            if (ada()) line("when others => null;");
            if (zig()) line("else => {},");
        }
        line(fortran() ? "end select" : ada() ? "end case;" : "}");
    }

    // ---- declarations
    std::string param_name(const ir::Param& p, bool copy) { return (copy ? "in_" : "") + local(p.sym->name); }
    std::string signature(const ir::MethodDecl& md) {
        where_ = md.name.value_or("");
        std::string params;
        std::set<std::string> saved_mut = mutated_;
        mutate_scan(md);
        const bool fn = !is_void(md.ret);
        for (std::size_t i = 0; i < md.params.size(); ++i) {
            const auto* p = ir::get<ir::Param>(md.params[i]);
            if (&md == main_) continue;
            const ir::TypeP type = p->type ? p->type : p->sym->type;
            const bool by_ref = md.sym && i < md.sym->refs.size() && md.sym->refs[i] != ir::PassMode::ByValue;
            if (by_ref) decline("a parameter passed by reference (" + where_ + ")");
            const bool copy = mutated_.contains(p->sym->name) && !fortran();
            const std::string n = fortran() ? local(p->sym->name) : param_name(*p, copy);
            params += (i ? (ada() ? "; " : ", ") : "") + (ada() ? n + " : " + ty(type) : zig() ? n + ": " + ty(type) : n);
        }
        mutated_ = saved_mut;
        const std::string name = fn_name(md.name.value_or(""));
        if (ada()) return std::string(fn ? "function " : "procedure ") + name + (md.params.empty() || &md == main_ ? "" : " (" + params + ")") + (fn ? " return " + ty(md.ret) : "");
        return name + "(" + params + ")";
    }
    void mutate_scan(const ir::MethodDecl& md) {
        std::vector<ir::Node*> roots;
        if (const auto* one = std::get_if<ir::Node*>(&md.body)) roots.push_back(*one);
        else roots = std::get<std::vector<ir::Node*>>(md.body);
        for (ir::Node* r : roots)
            if (r != nullptr)
                for (ir::Node* n : ir::walk(r)) {
                    ir::Node* target = nullptr;
                    if (const auto* a = ir::get<ir::Assign>(n)) target = a->target;
                    else if (const auto* u = ir::get<ir::Unary>(n); u != nullptr && (u->op == "++" || u->op == "--")) target = u->x;
                    if (const auto* nm = target ? ir::get<ir::Name>(target) : nullptr)
                        if (nm->sym->kind == ir::SymKind::Param) mutated_.insert(nm->sym->name);
                }
    }
    std::string global_decl(const ir::FieldDecl& f) {
        where_ = f.sym->name;
        const std::string n = mangle(f.sym->name);
        const ir::TypeP type = f.type ? f.type : f.sym->type;
        const std::string t = ty(type);
        if (is_string(type)) {
            if (fortran()) return "    " + t + " :: " + n + "\n";
            if (ada()) return "    " + n + " : " + t + " := Null_Unbounded_String;\n";
            return "var " + n + ": " + t + " = \"\";\n";
        }
        if (is_array(type)) {
            if (fortran()) return "    " + t + " :: " + n + "(:) => null()\n";
            if (ada()) return "    " + n + " : " + t + " := null;\n";
            return "var " + n + ": " + t + " = undefined;\n";
        }
        const bool boolean = prim_of(type)->prim == ir::Prim::Bool;
        if (fortran()) return "    " + t + " :: " + n + " = " + (boolean ? ".false." : "0") + "\n";
        if (ada()) return "    " + n + " : " + t + " := " + (boolean ? "False" : "0") + ";\n";
        return "var " + n + ": " + t + " = " + (boolean ? "false" : "0") + ";\n";
    }

    std::string procedure(const ir::MethodDecl& md, bool) {
        where_ = md.name.value_or("");
        names_.clear();
        used_.clear();
        decls_.clear();
        mutated_.clear();
        ignored_.clear();
        loops_.clear();
        out_.clear();
        depth_ = zig() ? 1 : 2;
        const bool fn = !is_void(md.ret);
        ret_ = md.ret;
        const bool is_main = &md == main_;
        mutate_scan(md);
        if (is_main)
            for (const ir::Node* p : md.params) ignored_.insert(ir::get<ir::Param>(p)->sym->name);
        std::set<std::string> used;
        {
            std::vector<ir::Node*> roots;
            if (const auto* one = std::get_if<ir::Node*>(&md.body)) roots.push_back(*one);
            else roots = std::get<std::vector<ir::Node*>>(md.body);
            for (ir::Node* r : roots)
                if (r != nullptr)
                    for (ir::Node* n : ir::walk(r))
                        if (const auto* nm = ir::get<ir::Name>(n)) used.insert(nm->sym->name);
        }
        const std::string sig = signature(md);
        if (ada()) specs_.push_back(sig);
        // parameters are named by signature(); declare their types and copies
        std::vector<std::string> pdecl, copies;
        for (std::size_t i = 0; i < md.params.size() && !is_main; ++i) {
            const auto* p = ir::get<ir::Param>(md.params[i]);
            const ir::TypeP type = p->type ? p->type : p->sym->type;
            const bool copy = mutated_.contains(p->sym->name) && !fortran();
            const std::string n = local(p->sym->name);
            if (fortran()) pdecl.push_back(is_array(type) ? ty(type) + " :: " + vn(type, n) : is_string(type) ? "character(len=*) :: " + n : ty(type) + ", value :: " + n);
            if (copy) copies.push_back(n);
            if (copy && ada()) decls_.push_back(n + " : " + ty(type) + " := in_" + n);
            if (copy && zig()) {
                line("var " + n + ": " + ty(type) + " = in_" + n + ";");
                line("_ = &" + n + ";");
            }
            if (!copy && zig() && !used.contains(p->sym->name)) line("_ = " + n + ";");
        }
        if (is_main) {
            for (const ir::FieldDecl* f : fields_) {
                if (f->init == nullptr) continue;
                where_ = f->sym->name;
                if (fortran() && is_array(f->type ? f->type : f->sym->type)) {
                    if (const auto* na = ir::get<ir::NewArray>(f->init)) make_array(mangle(f->sym->name), *na);
                    else line(mangle(f->sym->name) + " => " + expr(f->init).code);
                    continue;
                }
                line(mangle(f->sym->name) + (fortran() || zig() ? " = " : " := ") + expr(f->init).code + (fortran() ? "" : ";"));
            }
        }
        std::vector<ir::Node*> stmts;
        if (const auto* one = std::get_if<ir::Node*>(&md.body)) {
            if (*one != nullptr) {
                if (const auto* b = ir::get<ir::Block>(*one)) stmts = b->stmts;
                else stmts = {*one};
            }
        } else {
            stmts = std::get<std::vector<ir::Node*>>(md.body);
        }
        where_ = md.name.value_or("");
        for (ir::Node* s : stmts) stmt(s);
        std::string text;
        const std::string pad = zig() ? "" : "    ";
        if (fortran()) {
            const std::string name = fn_name(md.name.value_or(""));
            text += pad + "recursive " + (fn ? "function " : "subroutine ") + sig + (fn ? " result(r_)" : "") + "\n";
            for (const std::string& d : pdecl) text += pad + "    " + d + "\n";
            if (fn) text += pad + "    " + ty(md.ret) + " :: " + vn(md.ret, "r_") + "\n";
            for (const std::string& d : decls_) text += pad + "    " + d + "\n";
            text += out_ + pad + "end " + (fn ? "function " : "subroutine ") + name + "\n\n";
        } else if (ada()) {
            text += pad + sig + " is\n";
            for (const std::string& d : decls_) text += pad + "    " + d + ";\n";
            text += pad + "begin\n" + out_ + pad + "end " + fn_name(md.name.value_or("")) + ";\n\n";
        } else {
            text += "fn " + sig + " " + (fn ? ty(md.ret) : "void") + " {\n" + out_ + "}\n\n";
        }
        return text;
    }
};

std::optional<std::filesystem::path> find_tool(const char* env, const char* relative, const char* exe) {
    namespace stdfs = std::filesystem;
    const auto is_file = [](const stdfs::path& p) {
        std::error_code ec;
        return stdfs::is_regular_file(p, ec);
    };
    if (const auto e = fs::get_env(env); e && is_file(fs::from_text(*e))) return fs::from_text(*e);
    if (const auto own = toolfind::in_toolchains(relative)) return *own;
    if (const auto path = fs::get_env("PATH"))
        for (const std::string_view dir : text::split(*path, ';'))
            if (!dir.empty() && is_file(fs::from_text(dir) / exe)) return fs::from_text(dir) / exe;
    return std::nullopt;
}

}  // namespace

std::vector<File> files(std::span<ir::Node* const> units, Dialect dialect) {
    Emitter emitter(units, dialect);
    return emitter.run();
}

std::optional<std::filesystem::path> find_gfortran() { return find_tool("CB_GFORTRAN", "msys2/mingw64/bin/gfortran.exe", "gfortran.exe"); }
std::optional<std::filesystem::path> find_gnatmake() { return find_tool("CB_GNATMAKE", "msys2/mingw64/bin/gnatmake.exe", "gnatmake.exe"); }
std::optional<std::filesystem::path> find_zig() { return find_tool("CB_ZIG", "zig/zig.exe", "zig.exe"); }

}  // namespace cb::translate::backends::proc_l2
