// decompile/cpp_l2.cpp -- see cpp_l2.hpp.
#include "decompile/cpp_l2.hpp"
#include "decompile/windows_records.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <format>
#include <functional>
#include <optional>
#include <set>
#include <variant>

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "analyze/conventions.hpp"
#include "analyze/image.hpp"
#include "core/env.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "symbols/cpp_eh.hpp"
#include "symbols/demangle.hpp"
#include "core/text.hpp"

namespace cb::decompile::cpp_l2 {

namespace {

namespace ir = translate::ir;
using ir::Node;
using ir::TypeP;
namespace cx = symbols::cpp_classes;

bool word_char(char c) { return c == '_' || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

std::string ident(std::string_view part) {
    std::string s(part);
    if (s == "`anonymous namespace'") return "anonymous_namespace";
    std::string out;
    for (const char c : s) out.push_back(word_char(c) ? c : '_');
    while (!out.empty() && out.back() == '_') out.pop_back();
    while (out.find("__") != std::string::npos) out = text::replace_all(out, "__", "_");
    if (!out.empty() && out[0] >= '0' && out[0] <= '9') out = "_" + out;
    return out;
}

std::vector<std::string> name_parts(std::string_view name) {
    std::vector<std::string> out;
    int depth = 0;
    std::size_t from = 0;
    for (std::size_t k = 0; k < name.size(); ++k) {
        if (name[k] == '<') ++depth;
        if (name[k] == '>') --depth;
        if (depth == 0 && name.substr(k, 2) == "::") {
            out.emplace_back(name.substr(from, k - from));
            from = k + 2;
            ++k;
        }
    }
    out.emplace_back(name.substr(from));
    return out;
}

// A class that is a library's: the C++ library's, the runtime's, the template libraries, every template instance.
bool library_class(std::string_view name, std::string_view decorated) {
    if (name == decorated || name.find('<') != std::string_view::npos || name.find('`') != std::string_view::npos) return true;
    for (const std::string_view p : {"std::", "stdext::", "Concurrency::", "type_info", "__", "Microsoft::WRL::", "wil::", "wistd::", "ATL::"})
        if (name.starts_with(p)) return true;
    return false;
}

// ---------------------------------------------------------------------------------------------------------------- the model

struct Table {
    std::uint32_t offset = 0;
    std::uint64_t address = 0;
    std::vector<std::uint64_t> slots;
    std::optional<std::string> for_base;
};

struct Decl {
    std::size_t slot = 0;
    bool overrides = false;
    bool pure = false;
    std::uint64_t function = 0;
    std::pair<std::size_t, std::size_t> family;   // (class that introduces it, slot)
};

struct Field {
    std::int64_t offset = 0;
    std::int64_t bytes = 0;
    TypeP type;
    bool is_float = false;
    ir::SymP sym;
};

struct Cls {
    std::string decorated, name, leaf, cpp;
    std::vector<std::string> scope;
    std::vector<cx::BaseClass> bases;
    std::vector<Table> tables;
    bool synthetic = false;                 // a base known only from a derived class's table
    std::optional<std::size_t> base;        // the class its primary table extends
    std::vector<std::pair<std::size_t, std::int64_t>> secondary;   // (class, offset) of the other bases
    std::vector<std::uint64_t> slots;       // the primary table
    std::vector<std::pair<std::size_t, std::size_t>> family;
    std::vector<Decl> decls;
    std::vector<Decl> sec_decls;            // overrides of a secondary base's virtual functions (reached through a thunk)
    std::map<std::int64_t, Field> fields;   // by offset, this class's own
    std::vector<Node*> members;
    bool has_ctor = false;
    bool first_word = false;                // `first_word()` is called on its objects: an inline function of the source that gives their first member
    bool plain = false;                     // no table: known by the methods the program calls on its objects
    std::int64_t size = 0;
    std::int64_t align = 0;   // (its largest member's: what its size is a multiple of)
    std::int64_t room = 0;                  // the least room a function's frame gives an object of it (0: none seen): no object is bigger
    Node* node = nullptr;
};

enum class Role { Free, Virtual, Ctor, Dtor, Init, Wrapper, Thunk, Method };   // (Method: of a class, and in no table)

struct Fn {
    std::string name;
    Va va = 0;
    Node* tree = nullptr;    // the MethodDecl (a copy this module owns)
    bool ecx_object = false;  // (32-bit) its object is in ECX, its stack parameters all arguments
    Role role = Role::Free;
    std::size_t cls = 0;
    std::size_t decl = 0;
    std::string member;
    bool idiomatic = false;  // a ctor: a C++ constructor
    bool told_apart = false; // ... and another of its class differs from it in a number's sign alone: what it is given is cast to what it takes
    bool secondary = false;  // a virtual function overriding one of a secondary base (Fn::decl indexes the class's sec_decls)
    std::optional<std::size_t> this_cls;   // ... whose object is that base's sub-object (the compiler gave it the base's `this`)
    std::int64_t this_disp = 0;             // ... and where in the object that sub-object is
    std::vector<std::size_t> stores;   // classes whose table the function stores into its first argument, in order
    std::optional<Va> real_dtor;       // a deleting-destructor wrapper: the destructor it calls
    bool synthetic = false;            // made by outlining: a constructor that was inlined into a function
    bool implicit = false;             // the destructor the compiler made for a class whose source has none
    bool open_list = false;            // it takes more arguments than its parameters name: `...`
    bool printf = false;               // the program's inline printf (it calls the runtime's vfprintf)
    std::uint64_t eh_info = 0;         // a 32-bit function with exception handling: the address of its FuncInfo (from its frame record)
    bool cleans_up = false;            // ... and whether it has any, for a method too (whose `eh_info` is not kept: its catches are found by its address)
    std::map<const Node*, std::int32_t> states;   // ... and the unwinding state each node of its tree is in (from the record's state word)
    Node* pristine = nullptr;          // the function's L2 as the engine gave it (a funclet is folded into its parent from this)
    std::int64_t removes = 0;          // (32-bit) the bytes of arguments its return removes, the same at each
    bool shows_nothing = false;        // ... and whether its code shows that it gives nothing back
    bool shows_something = false;      // ... or that it does give something back (code built without optimisation)
    std::vector<analyze::conventions::Goto> gotos;   // ... and the source's `goto`s to a label at its end
    std::set<Va> above_zero;           // ... and where it compares a number without a sign with 0
    std::vector<analyze::conventions::Returned> returned;   // ... and the variables its values were in before it gave them back (code built without optimisation)
    std::vector<analyze::conventions::InlinedEnd> inlined;   // ... and where the source's inline functions ended in it
    std::optional<analyze::conventions::ReturnedChoice> choice;   // ... and whether it ends with `return c ? a : b;`
    std::vector<analyze::conventions::PairHandedOn> pairs;   // ... and what it hands structures of eight bytes to
    std::vector<std::pair<Va, Va>> held;   // ... and the calls whose value it holds while it makes another for the same expression
    std::vector<analyze::conventions::FrameStore> frame_puts;   // ... and where it puts values in its frame (code built without optimisation)
    std::set<Va> kept_after;   // ... and the functions whose value it puts in a variable each time
    std::map<Va, std::size_t> pushed_after;   // ... and how many values it pushes between a call (a function, an import's slot) and the next
    std::string thunk_to;              // an import's thunk: the name of the runtime function it jumps to
    bool is_virtual() const { return role == Role::Virtual; }
};

// ---------------------------------------------------------------------------------------------------------------- tree helpers

struct Maker {
    Arena& arena;
    template <class K>
    Node* make(K k, TypeP t = {}) const { return ir::make(arena, std::move(k), std::move(t)); }
    Node* name(const ir::SymP& s, TypeP t) const { return make(ir::Name{s}, std::move(t)); }
    Node* lit(std::int64_t v, TypeP t = {}) const {
        ir::Lit l;
        l.value = v;
        return make(std::move(l), t ? t : ir::class_type("int8"));
    }
    Node* str(std::string s) const {
        ir::Lit l;
        l.value = std::move(s);
        return make(std::move(l), ir::pointer_to(ir::class_type("char")));
    }
    Node* this_node(TypeP t = {}) const { return make(ir::This{}, std::move(t)); }
    Node* cast(Node* x, TypeP t) const {
        ir::Cast c;
        c.x = x;
        return make(std::move(c), std::move(t));
    }
    Node* unary(const char* op, Node* x, TypeP t) const {
        ir::Unary u;
        u.op = op;
        u.x = x;
        return make(std::move(u), std::move(t));
    }
    Node* binary(const char* op, Node* l, Node* r, TypeP t) const {
        ir::Binary b;
        b.op = op;
        b.left = l;
        b.right = r;
        return make(std::move(b), std::move(t));
    }
    Node* select(Node* obj, const ir::SymP& sym, TypeP t) const {
        ir::Select s;
        s.obj = obj;
        s.sym = sym;
        return make(std::move(s), std::move(t));
    }
    Node* empty() const { return make(ir::Empty{}); }
};

bool is_name_node(const Node* n) { return ir::get<ir::Name>(n) != nullptr; }

std::optional<std::int64_t> int_of(const Node* n) {
    if (n == nullptr) return std::nullopt;
    if (const auto* p = ir::get<ir::Paren>(n)) return int_of(p->x);
    if (const auto* c = ir::get<ir::Cast>(n)) return int_of(c->x);
    const auto* l = ir::get<ir::Lit>(n);
    if (l == nullptr) return std::nullopt;
    if (const auto* i = std::get_if<std::int64_t>(&l->value)) return *i;
    if (const auto* u = std::get_if<std::uint64_t>(&l->value)) return static_cast<std::int64_t>(*u);
    return std::nullopt;
}

// Whether the node is a constant (a number, or the string at an address that the code names): through casts and parentheses.
bool is_constant(const Node* n) {
    while (n != nullptr) {
        if (const auto* p = ir::get<ir::Paren>(n)) n = p->x;
        else if (const auto* c = ir::get<ir::Cast>(n)) n = c->x;
        else break;
    }
    return ir::is<ir::Lit>(n);
}

const Node* strip(const Node* n) {
    while (n != nullptr) {
        if (const auto* p = ir::get<ir::Paren>(n)) n = p->x;
        else break;
    }
    return n;
}
Node* strip(Node* n) { return const_cast<Node*>(strip(static_cast<const Node*>(n))); }

// A 32-bit method that reads ECX, never giving it a value, has its object there, whatever its stack parameters are: the first of
// those is an argument -- unless the body reads through it, when it is the object after all and ECX is only passed on.
bool object_in_ecx(Node* tree) {
    const auto* m = ir::get<ir::MethodDecl>(tree);
    const auto* p0 = m == nullptr || m->params.empty() ? nullptr : ir::get<ir::Param>(m->params[0]);
    if (p0 == nullptr || !p0->sym || p0->sym->name == "in_ECX") return false;
    bool reads = false, assigned = false, p0_dereferenced = false;
    const auto base_is_p0 = [&](const Node* x) {
        for (;;) {
            x = strip(x);
            if (const auto* cs = ir::get<ir::Cast>(x)) { x = cs->x; continue; }
            if (const auto* b = ir::get<ir::Binary>(x); b != nullptr && (b->op == "+" || b->op == "-")) { x = b->left; continue; }
            break;
        }
        const auto* nm = ir::get<ir::Name>(x);
        return nm != nullptr && nm->sym && nm->sym->name == p0->sym->name;
    };
    for (Node* n : ir::walk(tree)) {
        if (const auto* nm = ir::get<ir::Name>(n); nm != nullptr && nm->sym && nm->sym->name == "in_ECX") reads = true;
        if (const auto* a = ir::get<ir::Assign>(n))
            if (const auto* t = ir::get<ir::Name>(strip(a->target)); t != nullptr && t->sym && t->sym->name == "in_ECX") assigned = true;
        if (const auto* sel = ir::get<ir::Select>(n); sel != nullptr && sel->obj != nullptr && base_is_p0(sel->obj)) p0_dereferenced = true;
        if (const auto* u = ir::get<ir::Unary>(n); u != nullptr && u->op == "*" && base_is_p0(u->x)) p0_dereferenced = true;
        if (const auto* ix = ir::get<ir::Index>(n); ix != nullptr && base_is_p0(ix->arr)) p0_dereferenced = true;
    }
    return reads && !assigned && !p0_dereferenced;
}

bool is_name(const Node* n, const std::string& name) {
    const auto* nm = ir::get<ir::Name>(strip(n));
    return nm != nullptr && nm->sym && nm->sym->name == name;
}

// The last of the addresses a statement comes from (0: none is known).
Va last_origin(Node* st) {
    Va last = 0;
    for (const Node* x : ir::walk(st))
        if (x->origin)
            if (const auto* o = std::get_if<ir::OriginAddresses>(x->origin.get()); o != nullptr)
                for (const std::uint64_t at : o->at) last = std::max(last, static_cast<Va>(at));
    return last;
}

const ir::PtrType* ptr_of(const TypeP& t) { return t ? std::get_if<ir::PtrType>(&t->body) : nullptr; }

// The size of a scalar type in bytes (0: not one).
std::int64_t scalar_bytes(const TypeP& t) {
    if (!t) return 0;
    if (const auto* p = std::get_if<ir::PrimType>(&t->body)) {
        switch (p->prim) {
            case ir::Prim::Bool: case ir::Prim::I8: case ir::Prim::U8: case ir::Prim::Char: return 1;
            case ir::Prim::I16: case ir::Prim::U16: return 2;
            case ir::Prim::I32: case ir::Prim::U32: case ir::Prim::F32: return 4;
            case ir::Prim::I64: case ir::Prim::U64: case ir::Prim::F64: return 8;
            case ir::Prim::F80: return 10;
        }
    }
    if (const auto* c = std::get_if<ir::ClassType>(&t->body)) {
        if (c->name.size() > 1 && c->name.back() >= '1' && c->name.back() <= '8' &&
            (c->name.starts_with("int") || c->name.starts_with("uint") || c->name.starts_with("xunknown") || c->name.starts_with("float") ||
             c->name.starts_with("undefined")))
            return c->name.back() - '0';
    }
    if (ptr_of(t)) return 8;   // (a pointer: 8 on x64; the caller corrects for x86)
    return 0;
}

// A 32-bit number that is written `int`.
bool is_signed_word(const TypeP& t) {
    if (!t) return false;
    if (const auto* p = std::get_if<ir::PrimType>(&t->body)) return p->prim == ir::Prim::I32;
    const auto* c = std::get_if<ir::ClassType>(&t->body);
    return c != nullptr && (c->name == "int4" || c->name == "xunknown4" || c->name == "undefined4" || c->name == "int");
}

bool is_float(const TypeP& t) {
    if (!t) return false;
    if (const auto* p = std::get_if<ir::PrimType>(&t->body)) return p->prim == ir::Prim::F32 || p->prim == ir::Prim::F64 || p->prim == ir::Prim::F80;
    if (const auto* c = std::get_if<ir::ClassType>(&t->body)) return c->name.starts_with("float");
    return false;
}

TypeP scalar_of(std::int64_t bytes, bool flt) {
    if (flt) return ir::class_type(bytes == 4 ? "float4" : "float8");
    return ir::class_type("xunknown" + std::to_string(bytes));
}

// ---------------------------------------------------------------------------------------------------------------- the recoverer

class Recoverer {
public:
    explicit Recoverer(const Input& in) : in_(in), mk_{*in.arena}, pointer_(in.classes86 != nullptr ? 4 : 8) {}
    Recovered run();

private:
    const Input& in_;
    Maker mk_;
    std::int64_t pointer_;
    std::uint64_t base_ = 0;
    // A 32-bit program's data as one block, laid out as the image lays it out: its sections that are neither code nor resources,
    // from the first one's start to the last one's end. Its globals are places in the block and an address in it is a place in it,
    // so what the program keeps at an address stays where the program put it, wherever the program written is loaded.
    std::uint64_t block_lo_ = 0, block_hi_ = 0;
    ir::SymP block_sym_;
    bool in_block(std::uint64_t va) const { return block_hi_ != 0 && va >= block_lo_ && va < block_hi_; }
    Node* block_decl();                                        // the block: its bytes as the image starts them, as 4-byte words
    std::string linker_stub(Va va) const;
    bool takes_unsigned(Fn& f, std::size_t at);
    bool takes_as(Fn& f, std::size_t at, const TypeP& whole);
    Node* block_place(std::uint64_t va, const TypeP& type);    // the address va in the block, as the type
    std::vector<Cls> classes_;
    std::map<std::string, std::size_t> by_decorated_;
    std::vector<Fn> fns_;
    std::map<Va, std::size_t> fn_at_;
    std::map<std::string, Va> name_va_;
    std::map<std::string, std::string> std_by_id_;   // how a call of an identified library function is written, by the engine's spelling of its name
    std::map<std::string, Va> sanitized_va_;   // an identified function by its decorated name with every character that is no part of an identifier a `_`
    std::map<std::uint64_t, std::size_t> by_table_;
    std::set<std::uint64_t> table_addresses_;   // every table of virtual functions the type information names (a store of one is how a constructor and a destructor are found)
    std::map<std::string, ir::SymP> global_syms_;
    std::map<Va, Va> started_;              // a function the runtime runs before main, for an object outside the functions -> its place in the table of those
    std::vector<Node*> objects_;            // the definitions of those objects
    std::set<Va> made_by_objects_;          // the functions the compiler makes of them
    std::map<std::string, Node*> globals_;
    std::vector<Node*> global_order_;
    Stats stats_;
    std::set<std::string> used_helpers_;
    std::map<std::string, std::set<std::string>> cookie_values_;   // by function: the variables that hold what the stack cookie's check returned (the register the engine took for the result)
    std::set<std::string> unwritten_from_;   // the functions that call a function of the C++ library that no template says how to write

    // model
    template <class Classes>
    void load(const Classes& c);
    void order_and_name();
    void slots_and_decls();
    void synthesize_bases();
    void assign_roles();
    std::vector<std::size_t> stores_of(const Fn& f) const;
    bool is_purecall(std::uint64_t va) const;
    bool is_deleting_wrapper(const Fn& f, Va& dtor) const;

    // rewriting
    struct Ctx {
        Fn* fn = nullptr;
        Cls* cls = nullptr;
        ir::SymP this_sym;
        TypeP this_type;   // the type of the object's parameter, where the function says it
        ir::SymP self;   // (the sym of the method being written)
        std::map<std::string, Node*> tables;   // a local holding `*object` (the object's table): by the local's name
        std::map<std::string, std::pair<Node*, std::int64_t>> slots;   // a local holding a function of an object's table: (the object, the byte offset)
        std::map<std::string, std::size_t> local_class;   // a local known to hold an object of a class (from `new`, from dynamic_cast)
        std::map<const Node*, std::vector<std::pair<ir::SymP, Node*>>> surplus_of;   // a call: the pushes it was given that are the next call's (a 32-bit program)
        std::set<std::string> once_constant;   // locals the function assigns once, a constant (the address of a string)
        std::set<const Node*> alone;           // the calls that are statements of their own: nobody takes what they give
        std::set<const Node*> left_for_printf; // the calls before one of the program's own printf, which takes what they were given too many
        std::map<const Node*, std::size_t> passed_on;   // a call: how many of its last arguments the call after it is given too (a 32-bit program)
        std::vector<Node*> carried;            // those, kept in locals, for the next call of printf
        std::vector<ir::SymP> temps;           // the locals made for them
        std::set<std::string> aliases;         // locals that hold the object (`psStack_8 = this`): the same object
        std::set<std::string> dropped;         // locals that were given the result of a call that is gone (the stack cookie's check)
        std::set<std::string> traps;           // a local holding the address of the debugger trap (`swi`): what follows calls it
    };
    void rewrite(Node*& n, Ctx& c);
    Node* as_taken(Node* x, const TypeP& was, std::string_view op) const;
    Node* negated(Node* x) const;
    Node* pre(Node* n, Ctx& c);
    Node* post(Node* n, Ctx& c);
    Node* this_access(Node* n, Ctx& c);
    std::optional<std::pair<std::int64_t, TypeP>> this_offset(Node* lvalue, Ctx& c);
    Node* field_access(Ctx& c, std::int64_t off, const TypeP& type, bool vptr_ok);
    Node* raw_access(std::int64_t off, const TypeP& type);
    Node* recognise_call(Node* n, Ctx& c);
    Node* virtual_call(Node* n, Ctx& c);
    void note_passed_on(Node* tree, Ctx& c) const;
    Node* string_or_global(Node* n);
    Node* array_loop(Node* n);   // the runtime's loop over an array's elements (`eh vector constructor iterator`): the loop, calling the function on each
    std::optional<Va> callee(const Node* target) const;
    bool first_is_a_number(const Fn& f) const;
    Node* data_pointer(std::uint64_t va, const TypeP& type);
    std::optional<std::string> c_string_at(std::uint64_t va) const;
    Node* global_for(const std::string& name, const TypeP& type);
    std::string class_at_descriptor(std::uint64_t va) const;
    std::optional<std::size_t> class_named(const std::string& decorated) const;
    TypeP class_ptr(std::size_t i) const { return ir::pointer_to(ir::class_type(classes_[i].cpp)); }

    // building
    void build_class(std::size_t i);
    Node* method_node(Fn& f);
    Node* function_node(Fn& f);
    void layout_fields();

    std::map<Va, std::string> data_names_;
    const bool of_the_time_ = env::flag("CB_CPP_BEFORE_1998");   // (written for a compiler of before 1998: what the order it works an expression out in allows)
    void finish_roles();
    std::vector<Va> stub_targets(Va va) const;
    void find_starts();
    void constructors_of_static_objects();
    void constructors_of_frame_objects();
    bool tell_apart(Fn& f, std::vector<Fn*>& others);
    void static_objects();
    const Decl& decl_of(const Fn& f) const { return f.secondary ? classes_[f.cls].sec_decls[f.decl] : classes_[f.cls].decls[f.decl]; }
    std::string member_name(const std::pair<std::size_t, std::size_t>& family) const;
    std::map<std::size_t, std::set<std::pair<std::size_t, std::size_t>>> slot_families_;
    // A virtual function's family by the name one of its functions is known by (the description's <Class>__<method>: an accepted name,
    // a named body): every override, and every call through the table, is that method.
    std::map<std::pair<std::size_t, std::size_t>, std::string> family_names_;
    void thunk_overrides();
    std::optional<std::int64_t> frame_total(Va va) const;
    std::optional<std::pair<std::string, std::int64_t>> throw_info(std::uint64_t at) const;
    TypeP exception_type(const std::string& decorated, std::int64_t size);
    bool wire_try_catch(Fn& f);
    void write_catches(Fn& f);
    bool throws(const Node& call);
    std::set<std::uint64_t> destroying_;          // the pieces that destroy a function's objects, and the destructors they go to
    std::map<std::string, bool> imports_throw_;   // the imports by the names the engine gives them: whether an exception can come out of a call
    symbols::cpp_eh::Functions eh_;
    std::map<Va, const symbols::cpp_eh::Function*> eh_at_;   // the functions with try blocks, by address
    std::map<std::string, std::int64_t> thrown_;              // the structures thrown or caught that are no class of the program: their sizes
    void open_lists();
    void gather_frame_objects();
    void outline_inlined_constructors();
    void local_objects();
    void written_destructors(const std::map<Va, std::size_t>& made, const std::map<std::string, std::size_t>& by_cpp);
    void adopt_methods();
    void plain_classes(const std::set<Va>& candidates);
    struct ValueFolder;
    void fold_values();
    void object_parameters();
    void returned_variables();
    void narrow_results();
    void mark_inlined();
    void write_gotos();
    void compare_with_zero();
    void drop_unread(Fn& f);
    void drop_results();
    void place_variables();
    void returned_choices();
    void pairs_by_value();
    void objects_by_value();
    Node* as_pair(Node* first, Node* second, const ir::MethodDecl& in) const;
    void split_variables(Fn& f);
    std::int64_t place_of(const Fn& f, Node* st) const;
    Node* low_part(Node* x, int bytes, bool& sure) const;
    void narrow_locals(Fn& f);
    std::size_t join_records(Fn& f);
    std::size_t system_records(Fn& f);
    void read_code();
    std::optional<Va> called_by(const ir::Call& c) const;
    std::map<std::string, std::optional<describe::Declared>> declared_;   // the system's functions' declarations, as they are asked for
    std::map<std::string, TypeP> record_types_;                           // the system's structures, by name
    std::map<std::string, Va> slot_of_;                                   // an import's slot, by the name the engine gives it
    std::map<std::pair<std::string, std::string>, Va> method_at_;         // {class, method}
    std::map<Va, std::size_t> sizes_;                         // each function as big as the program had it
    void return_nothing();
    void return_leftovers();
    void give_nothing(Fn& f);
    struct Leftover {
        Node* st = nullptr;     // `v = f();`
        Node* call = nullptr;
        bool returned = false;  // (a `return v;` comes after it)
    };
    std::vector<Leftover> leftovers(const Fn& f, const std::function<bool(const Node*)>& is) const;
    std::map<std::pair<std::size_t, std::size_t>, std::size_t> family_params_;   // parameters (besides `this`) of each virtual function's slot
    std::set<std::pair<std::size_t, std::size_t>> family_void_;   // those whose functions give nothing back
    std::map<std::pair<std::size_t, std::size_t>, std::size_t> family_weight_;   // how many classes declare it
    std::set<std::pair<std::size_t, std::size_t>> dtor_family_;
    std::optional<std::size_t> class_of_pointer(const TypeP& t) const;
    TypeP type_hint(const Node* n) const;
    Recovered assemble();
    Recovered layout_and_unit();
    void note_tables(Node* tree, Ctx& ctx);
    void merge_frame_arrays(Node* tree);
    void strip_seh(Node* tree, Fn* f = nullptr);
    std::map<std::uint64_t, const symbols::cpp_eh::Function*> eh_by_info_;   // a 32-bit function's table by the FuncInfo's address
    bool library_function(const Fn& f) const;
    ir::SymP vptr_sym_;
    std::optional<std::size_t> sub_object_;   // while a function is rewritten: the class whose sub-object its `this` is
    std::size_t sub_object_of_ = 0;           // ... the class it is a sub-object of
    std::int64_t sub_object_at_ = 0;          // ... and where in it
    // The cast of a pointer to class `from` to its base `to` at `disp`: a base the class holds twice (two of its bases derive from it)
    // is reached through the base at the same place that derives from it -- C++ refuses the cast straight to it as ambiguous.
    Node* base_cast(Node* obj, std::size_t from, std::size_t to, std::int64_t disp) {
        // (where `to` is held in class k: the places)
        const auto places_in = [&](std::size_t k) {
            std::set<std::pair<std::size_t, std::int64_t>> held;
            std::function<void(std::size_t, std::int64_t, int)> walk = [&](std::size_t c, std::int64_t at, int depth) {
                if (depth > 16 || !held.emplace(c, at).second) return;
                if (classes_[c].base) walk(*classes_[c].base, at, depth + 1);
                for (const auto& [sb, d] : classes_[c].secondary) walk(sb, at + d, depth + 1);
            };
            walk(k, 0, 0);
            std::set<std::int64_t> at;
            for (const auto& [c, off] : held)
                if (c == to) at.insert(off);
            return at;
        };
        const auto cast_to = [&](Node* x, std::size_t k) {
            ir::Cast cs;
            cs.conv = ir::ConvKind::RefCast;
            cs.x = x;
            return mk_.make(std::move(cs), class_ptr(k));
        };
        // down the path: while `to` is held more than once, step to the base (primary, or secondary) that holds it at the place
        std::size_t k = from;
        std::int64_t at = disp;
        if (env::get("CB_CPP_L2_TRACE").value_or("") == "7") {
            std::string ps;
            for (const std::int64_t p : places_in(from)) ps += std::format(" {:#x}", p);
            std::fprintf(stderr, "cpp_l2: base_cast %s -> %s at %#llx; held at%s\n", classes_[from].cpp.c_str(), classes_[to].cpp.c_str(), static_cast<long long>(disp), ps.c_str());
        }
        for (int step = 0; step < 16 && k != to && places_in(k).size() > 1; ++step) {
            std::optional<std::pair<std::size_t, std::int64_t>> next;
            if (classes_[k].base && *classes_[k].base != to && places_in(*classes_[k].base).contains(at)) next = std::make_pair(*classes_[k].base, at);
            for (const auto& [sb, d] : classes_[k].secondary)
                if (!next && sb != to && at >= d && places_in(sb).contains(at - d)) next = std::make_pair(sb, at - d);
            if (!next) break;
            obj = cast_to(obj, next->first);
            k = next->first;
            at = next->second;
        }
        return cast_to(obj, to);
    }
    Node* make_this(TypeP t = {}) {
        Node* self = mk_.this_node(t);
        if (!sub_object_) return self;
        return base_cast(self, sub_object_of_, *sub_object_, sub_object_at_);
    }
};

// ---------------------------------------------------------------------------------------------------------------- model

template <class Classes>
void Recoverer::load(const Classes& c) {
    for (const auto& [decorated, k] : c.classes) {
        if (k.primary() == nullptr || library_class(k.name, k.decorated)) continue;
        Cls cls;
        cls.decorated = k.decorated;
        cls.name = k.name;
        cls.bases = k.bases;
        for (const auto& t : k.vtables) {
            Table tb;
            tb.offset = t.offset;
            tb.address = t.address;
            table_addresses_.insert(t.address);
            tb.for_base = t.for_base;
            tb.slots.assign(t.slots.begin(), t.slots.end());
            cls.tables.push_back(std::move(tb));
        }
        classes_.push_back(std::move(cls));
    }
}

void Recoverer::order_and_name() {
    // bases first, by the primary base each names
    std::vector<Cls> ordered;
    std::map<std::string, const Cls*> pending;
    for (const Cls& c : classes_) pending[c.decorated] = &c;
    std::set<std::string> placed;
    std::function<void(const Cls&)> place = [&](const Cls& c) {
        if (!placed.insert(c.decorated).second) return;
        for (const cx::BaseClass& b : c.bases)
            if (b.direct && !b.is_virtual())
                if (const auto it = pending.find(b.decorated); it != pending.end()) place(*it->second);
        ordered.push_back(c);
    };
    for (const Cls& c : classes_) place(c);
    classes_ = std::move(ordered);
    std::set<std::string> full;
    for (Cls& k : classes_) {
        std::vector<std::string> parts;
        for (const std::string& p : name_parts(k.name)) parts.push_back(ident(p));
        k.leaf = parts.back();
        parts.pop_back();
        k.scope = parts;
        full.insert(text::join(k.scope, "::") + (k.scope.empty() ? "" : "::") + k.leaf);
    }
    std::set<std::string> taken;
    for (Cls& k : classes_) {
        std::string prefix;
        bool clash = false;
        for (const std::string& s : k.scope) {
            prefix += (prefix.empty() ? "" : "::") + s;
            if (full.contains(prefix)) clash = true;
        }
        if (clash) {
            std::vector<std::string> all = k.scope;
            all.push_back(k.leaf);
            k.leaf = text::join(all, "_");
            k.scope.clear();
        }
        k.cpp = text::join(k.scope, "::") + (k.scope.empty() ? "" : "::") + k.leaf;
        for (int n = 2; k.leaf.empty() || taken.contains(k.cpp); ++n) {
            k.leaf = (k.leaf.empty() ? "Class" : k.leaf) + "_" + std::to_string(n);
            k.cpp = text::join(k.scope, "::") + (k.scope.empty() ? "" : "::") + k.leaf;
        }
        taken.insert(k.cpp);
    }
    for (std::size_t i = 0; i < classes_.size(); ++i) by_decorated_[classes_[i].decorated] = i;
}

// A base a derived class has (at an offset, with a table of its own in the derived class's) that no complete object of its own made
// a table for: declared from the derived class's table for it.
void Recoverer::synthesize_bases() {
    const std::size_t n = classes_.size();
    for (std::size_t i = 0; i < n; ++i) {
        for (const Table& t : std::vector<Table>(classes_[i].tables)) {
            if (t.offset == 0 || !t.for_base) continue;
            std::string decorated;
            std::string name = *t.for_base;
            for (const cx::BaseClass& b : classes_[i].bases)
                if (b.name == name) decorated = b.decorated;
            if (decorated.empty() || by_decorated_.contains(decorated) || library_class(name, decorated)) continue;
            Cls s;
            s.decorated = decorated;
            s.name = name;
            s.synthetic = true;
            Table own = t;
            own.offset = 0;
            s.tables.push_back(own);
            std::vector<std::string> parts;
            for (const std::string& p : name_parts(name)) parts.push_back(ident(p));
            s.leaf = parts.back();
            parts.pop_back();
            s.scope = parts;
            s.cpp = text::join(s.scope, "::") + (s.scope.empty() ? "" : "::") + s.leaf;
            // before the class that derives from it
            classes_.insert(classes_.begin() + static_cast<std::ptrdiff_t>(i), std::move(s));
            by_decorated_.clear();
            for (std::size_t k = 0; k < classes_.size(); ++k) by_decorated_[classes_[k].decorated] = k;
            return synthesize_bases();   // (indices moved: start again)
        }
    }
}

bool Recoverer::is_purecall(std::uint64_t va) const {
    const auto it = in_.names->find(static_cast<Va>(va));
    if (it != in_.names->end() && it->second == "_purecall") return true;
    const auto f = fn_at_.find(static_cast<Va>(va));
    if (f == fn_at_.end()) return false;
    for (const Node* n : ir::walk(fns_[f->second].tree))
        if (const auto* c = ir::get<ir::Call>(n))
            if (const auto* nm = ir::get<ir::Name>(c->target); nm != nullptr && nm->sym && nm->sym->name == "_purecall") return true;
    return false;
}

void Recoverer::slots_and_decls() {
    for (std::size_t i = 0; i < classes_.size(); ++i) {
        Cls& k = classes_[i];
        const Table* primary = nullptr;
        for (const Table& t : k.tables)
            if (t.offset == 0) primary = &t;
        if (primary == nullptr) continue;
        k.slots = primary->slots;
        for (const cx::BaseClass& b : k.bases) {
            if (!b.direct || b.is_virtual()) continue;
            const auto it = by_decorated_.find(b.decorated);
            if (it == by_decorated_.end()) continue;
            if (b.mdisp == 0) {
                if (classes_[it->second].slots.size() <= k.slots.size() && it->second < i) k.base = it->second;
            } else {
                k.secondary.emplace_back(it->second, b.mdisp);
            }
        }
        const std::size_t inherited = k.base ? classes_[*k.base].slots.size() : 0;
        for (std::size_t s = 0; s < k.slots.size(); ++s) {
            if (s < inherited) {
                k.family.push_back(classes_[*k.base].family[s]);
                if (k.slots[s] == classes_[*k.base].slots[s]) continue;
                k.decls.push_back({s, true, false, k.slots[s], k.family.back()});
            } else {
                k.family.emplace_back(i, s);
                k.decls.push_back({s, false, false, k.slots[s], k.family.back()});
            }
            k.decls.back().pure = is_purecall(k.slots[s]);
        }
    }
}

std::vector<std::size_t> Recoverer::stores_of(const Fn& f) const {
    std::vector<std::size_t> out;
    const auto* m = ir::get<ir::MethodDecl>(f.tree);
    if (m == nullptr || m->params.empty()) return out;
    const auto* p0 = ir::get<ir::Param>(m->params[0]);
    if (p0 == nullptr || !p0->sym) return out;
    const std::string pname = p0->sym->name;
    // statements in order (the top level and what it nests)
    std::function<void(Node*)> scan = [&](Node* s) {
        if (s == nullptr) return;
        if (const auto* e = ir::get<ir::ExprStmt>(s)) {
            const auto* a = ir::get<ir::Assign>(e->expr);
            if (a != nullptr && !a->op) {
                const auto v = int_of(a->value);
                Node* t = strip(a->target);
                bool at_zero = false;
                if (const auto* sel = ir::get<ir::Select>(t)) {
                    const auto* u = ir::get<ir::Unary>(strip(sel->obj));
                    at_zero = u != nullptr && u->op == "*" && is_name(u->x, pname) && sel->sym && sel->sym->name == "f_0";
                } else if (const auto* u = ir::get<ir::Unary>(t)) {
                    at_zero = u->op == "*" && (is_name(u->x, pname) || is_name(ir::get<ir::Cast>(strip(u->x)) ? ir::get<ir::Cast>(strip(u->x))->x : nullptr, pname));
                }
                if (at_zero && v)
                    if (const auto c = by_table_.find(static_cast<std::uint64_t>(*v)); c != by_table_.end()) out.push_back(c->second);
            }
            return;
        }
        if (const auto* b = ir::get<ir::Block>(s)) for (Node* x : b->stmts) scan(x);
        if (const auto* i = ir::get<ir::If>(s)) {
            for (Node* x : ir::statements(i->then)) scan(x);
            for (Node* x : ir::statements(i->orelse)) scan(x);
        }
    };
    for (Node* s : ir::statements(m->body)) scan(s);
    return out;
}

// A virtual deleting destructor's wrapper: it calls a destructor on `this`, then deletes the memory when its second argument says so.
bool Recoverer::is_deleting_wrapper(const Fn& f, Va& dtor) const {
    const auto* m = ir::get<ir::MethodDecl>(f.tree);
    if (m == nullptr || m->params.size() < 2) return false;
    const std::string p0 = ir::get<ir::Param>(m->params[0])->sym->name, p1 = ir::get<ir::Param>(m->params[1])->sym->name;
    bool tests_flag = false;
    std::optional<Va> called;
    for (Node* n : ir::walk(f.tree)) {
        if (const auto* i = ir::get<ir::If>(n)) {
            const auto* b = ir::get<ir::Binary>(strip(i->cond));
            if (b != nullptr && b->op == "!=" && int_of(b->right) == 0) {
                const auto* a = ir::get<ir::Binary>(strip(b->left));
                if (a != nullptr && a->op == "&" && is_name(a->left, p1) && int_of(a->right) == 1) tests_flag = true;
            }
        }
        if (const auto* c = ir::get<ir::Call>(n); c != nullptr && !c->args.empty() && is_name(c->args[0], p0) && !called) {
            if (const auto v = callee(c->target)) {
                const auto it = fn_at_.find(*v);
                if (it != fn_at_.end() && fns_[it->second].va != f.va) called = *v;
            }
        }
    }
    if (tests_flag && called) {
        dtor = *called;
        return true;
    }
    return false;
}

std::optional<Va> Recoverer::callee(const Node* target) const {
    const auto* nm = ir::get<ir::Name>(strip(target));
    if (nm == nullptr || !nm->sym || nm->sym->kind != ir::SymKind::Function) return std::nullopt;
    const std::string& n = nm->sym->name;
    if (const auto it = name_va_.find(n); it != name_va_.end()) return it->second;
    if (n.starts_with("func_0x")) {
        if (const auto v = text::parse_int<std::uint64_t>(std::string_view(n).substr(7), 16)) return static_cast<Va>(*v);
    }
    if (const auto it = sanitized_va_.find(n); it != sanitized_va_.end()) return it->second;   // (a library function the module names: by the name the engine writes it)
    return std::nullopt;
}

void Recoverer::assign_roles() {
    for (std::size_t i = 0; i < classes_.size(); ++i)
        if (!classes_[i].tables.empty())
            for (const Table& t : classes_[i].tables)
                if (t.offset == 0) by_table_[t.address] = i;
    // the virtual functions: a function that is the one declaration of one class, and in no other table but by derived classes
    std::map<std::uint64_t, std::vector<std::pair<std::size_t, std::size_t>>> declared_at;
    for (std::size_t i = 0; i < classes_.size(); ++i)
        for (std::size_t d = 0; d < classes_[i].decls.size(); ++d) declared_at[classes_[i].decls[d].function].emplace_back(i, d);
    std::map<std::uint64_t, std::vector<std::tuple<std::size_t, std::uint32_t, std::size_t>>> places;
    for (std::size_t i = 0; i < classes_.size(); ++i)
        for (const Table& t : classes_[i].tables)
            for (std::size_t s = 0; s < t.slots.size(); ++s) {
                // (a derived class's table for a base's sub-object holds the base's own functions: they are the base's)
                if (t.offset != 0 && t.for_base && !classes_[i].synthetic)
                    if (const auto b = by_decorated_.find([&] {
                            for (const cx::BaseClass& bc : classes_[i].bases)
                                if (bc.name == *t.for_base) return bc.decorated;
                            return std::string();
                        }());
                        b != by_decorated_.end()) {
                        places[t.slots[s]].emplace_back(b->second, 0, s);
                        continue;
                    }
                places[t.slots[s]].emplace_back(i, t.offset, s);
            }
    auto derives = [&](std::size_t x, std::size_t from) {
        for (std::optional<std::size_t> at = x; at; at = classes_[*at].base)
            if (*at == from) return true;
        return false;
    };
    for (const auto& [function, at] : declared_at) {
        const auto f = fn_at_.find(static_cast<Va>(function));
        if (at.size() != 1 || f == fn_at_.end()) continue;
        const auto [i, d] = at.front();
        bool alone = true;
        for (const auto& [c, offset, slot] : places[function])
            if (offset != 0 || slot != classes_[i].decls[d].slot || !derives(c, i)) alone = false;
        if (!alone || classes_[i].decls[d].pure) continue;
        Fn& fn = fns_[f->second];
        fn.role = Role::Virtual;
        fn.cls = i;
        fn.decl = d;
    }
    // the stores of tables
    for (Fn& f : fns_) {
        f.stores = stores_of(f);
        bool iob = false, vfprintf = false, spilled = false;
        for (const Node* n : ir::walk(f.tree))
            if (const auto* c = ir::get<ir::Call>(n)) {
                const auto* nm = ir::get<ir::Name>(c->target);
                if (nm == nullptr || !nm->sym) continue;
                if (nm->sym->name == "__acrt_iob_func") iob = true;
                std::string callee_name = nm->sym->name;
                if (const auto v = callee(c->target))
                    if (const auto it = in_.names->find(*v); it != in_.names->end()) callee_name += " " + it->second;
                if (callee_name.find("vfprintf") != std::string::npos) vfprintf = true;
            }
        for (const Node* n : ir::walk(f.tree))
            if (const auto* u = ir::get<ir::Unary>(n); u != nullptr && u->op == "&")
                if (const auto* nm = ir::get<ir::Name>(strip(u->x)); nm != nullptr && nm->sym && (nm->sym->name.find("StackX") != std::string::npos || nm->sym->name.starts_with("param_"))) spilled = true;
        f.printf = iob && (vfprintf || spilled);
        if (const std::string import = of_the_time_ ? linker_stub(f.va) : std::string(); !import.empty()) {   // (`jmp [slot]`: what it is called for is the import)
            f.thunk_to = import;
            continue;
        }
        // a thunk: its whole body calls one function of the runtime, with no argument, and may hand its result on (`x = malloc(); return x;`)
        if (const auto* m = ir::get<ir::MethodDecl>(f.tree); m != nullptr && !f.printf) {
            const std::vector<Node*> body = ir::statements(m->body);
            std::size_t calls = 0, others = 0;
            std::string target;
            for (Node* st : body) {
                const auto* e = ir::get<ir::ExprStmt>(st);
                const auto* given = ir::get<ir::Return>(st);
                const Node* value = e != nullptr ? e->expr : given != nullptr ? strip(given->expr) : nullptr;
                if (const auto* a = value != nullptr ? ir::get<ir::Assign>(value) : nullptr; a != nullptr && !a->op && ir::is<ir::Name>(strip(a->target))) value = strip(a->value);
                while (value != nullptr && ir::is<ir::Cast>(value)) value = strip(ir::get<ir::Cast>(value)->x);
                const auto* c = value != nullptr ? ir::get<ir::Call>(value) : nullptr;
                const auto* nm = c != nullptr ? ir::get<ir::Name>(c->target) : nullptr;
                if (given != nullptr && value != nullptr && c == nullptr && !ir::is<ir::Name>(value)) ++others;   // (it gives something else)
                const bool handed_on = c != nullptr && [&] {   // (nothing given to it, or the function's own parameters, all of them in their order)
                    if (c->args.empty()) return true;
                    if (nm == nullptr || !nm->sym || nm->sym->name != "_CxxThrowException") return false;   // (another could be the source's own wrapper of the function)
                    if (c->args.size() != m->params.size()) return false;
                    for (std::size_t k = 0; k < c->args.size(); ++k) {
                        const Node* x = strip(c->args[k]);
                        while (const auto* cs = ir::get<ir::Cast>(x)) x = strip(cs->x);
                        if (const auto* p = ir::get<ir::Param>(m->params[k]); p == nullptr || !p->sym || !is_name(x, p->sym->name)) return false;
                    }
                    return true;
                }();
                if (nm != nullptr && nm->sym && handed_on && !name_va_.contains(nm->sym->name)) {
                    ++calls;
                    target = nm->sym->name;
                } else if (const auto* own = ir::get<ir::Local>(st); !ir::is<ir::Return>(st) && !ir::is<ir::Comment>(st) && (own == nullptr || own->init != nullptr)) {
                    ++others;
                }
            }
            if (calls == 1 && others == 0 && !target.starts_with("func_0x")) f.thunk_to = target == "free" ? "operator delete" : target;
        }
    }
    // __security_check_cookie of a 32-bit program, carried in the program text: it compares its argument with the cookie and stops the program
    for (Fn& f : fns_) {
        const auto* m = ir::get<ir::MethodDecl>(f.tree);
        if (m == nullptr || m->params.size() != 1 || !f.thunk_to.empty()) continue;
        bool trap = false, compares_global = false;
        for (const Node* n : ir::walk(f.tree)) {
            if (const auto* c = ir::get<ir::Call>(n))
                if (const auto* nm = ir::get<ir::Name>(c->target); nm != nullptr && nm->sym && nm->sym->name == "swi") trap = true;
            if (const auto* b = ir::get<ir::Binary>(n); b != nullptr && (b->op == "==" || b->op == "!="))
                if (const auto* g = ir::get<ir::Name>(strip(b->right)); g != nullptr && g->sym && g->sym->kind == ir::SymKind::Global) compares_global = true;
        }
        if (trap && compares_global && ir::walk(f.tree).size() < 40) f.thunk_to = "__security_check_cookie";
    }
    // operator new, when the program carries it: it asks malloc for the memory and throws when there is none (the calls are thunks of imports)
    for (Fn& f : fns_) {
        bool malloc_call = false, throws = false;
        for (const Node* n : ir::walk(f.tree))
            if (const auto* c = ir::get<ir::Call>(n))
                if (const auto* nm = ir::get<ir::Name>(c->target); nm != nullptr && nm->sym) {
                    std::string name = nm->sym->name;
                    if (const auto v = callee(c->target))
                        if (const auto it = fn_at_.find(*v); it != fn_at_.end() && !fns_[it->second].thunk_to.empty()) name = fns_[it->second].thunk_to;
                    if (name == "malloc") malloc_call = true;
                    if (name == "_callnewh" || name == "_CxxThrowException") throws = true;
                }
        if (malloc_call && throws) f.thunk_to = "operator new";
    }
    // the deleting destructor of the runtime's own type_info, which the runtime's import library carries into a program that throws: nobody's source
    for (Fn& f : fns_) {
        if (!f.thunk_to.empty()) continue;
        for (const Node* n : ir::walk(f.tree)) {
            const auto* c = ir::get<ir::Call>(n);
            const auto* nm = c != nullptr ? ir::get<ir::Name>(c->target) : nullptr;
            if (nm == nullptr || !nm->sym) continue;
            std::string name = nm->sym->name;
            if (const auto v = callee(c->target))
                if (const auto it = fn_at_.find(*v); it != fn_at_.end() && !fns_[it->second].thunk_to.empty()) name = fns_[it->second].thunk_to;
            if (name.find("1type_info") != std::string::npos) {
                f.thunk_to = "type_info's destructor";
                break;
            }
        }
    }
    // deleting-destructor wrappers (virtual, slot of a class whose function tests the flag and calls a destructor)
    for (Fn& f : fns_) {
        Va dtor = 0;
        if (f.role == Role::Virtual && is_deleting_wrapper(f, dtor) && f.stores.empty()) {
            f.role = Role::Wrapper;
            f.real_dtor = dtor;
        }
    }
    std::set<Va> dtors;
    for (const Fn& f : fns_)
        if (f.role == Role::Wrapper) dtors.insert(*f.real_dtor);
    // (what some call gives more than its object: a destructor is given its object alone -- BassMusicInterface's constructor at 0x4fb4d0,
    // which returns nothing the engine sees, is called with its window by CustomBassMusicInterface's and by SexyAppBase)
    std::set<Va> given_more;
    for (const Fn& f : fns_)
        for (const Node* n : ir::walk(f.tree))
            if (const auto* c = ir::get<ir::Call>(n); c != nullptr && c->args.size() >= 2)
                if (const auto v = callee(c->target)) given_more.insert(*v);
    // (what some call is given memory `operator new` just returned: a constructor builds an object there, a destructor never runs on it --
    // WinTwistApp's constructor, with exception handling and no return of its object the engine saw, was taken for its destructor, and
    // WinMain's `new WinTwistApp` destroyed the memory and kept 0)
    std::set<Va> built_on_new;
    if (in_.identified != nullptr)
        for (const Fn& f : fns_) {
            std::set<std::string> fresh;
            for (const Node* n : ir::walk(f.tree))
                if (const auto* a = ir::get<ir::Assign>(n))
                    if (const auto* c = ir::get<ir::Call>(strip(a->value)))
                        if (const auto v = callee(c->target); v && in_.identified->contains(*v)) {
                            const std::string& nm = in_.identified->at(*v);
                            if (nm.starts_with("??2@") || nm.starts_with("??_U@"))
                                if (const auto* t = ir::get<ir::Name>(strip(a->target)); t != nullptr && t->sym) fresh.insert(t->sym->name);
                        }
            if (fresh.empty()) continue;
            for (const Node* n : ir::walk(f.tree))
                if (const auto* c = ir::get<ir::Call>(n); c != nullptr && !c->args.empty()) {
                    const Node* x = strip(c->args[0]);
                    while (const auto* cs = ir::get<ir::Cast>(x)) x = strip(cs->x);
                    if (const auto* nm = ir::get<ir::Name>(x); nm != nullptr && nm->sym && fresh.contains(nm->sym->name))
                        if (const auto v = callee(c->target)) built_on_new.insert(*v);
                }
        }
    // (and what a constructor calls on its own object, before anything else it is -- its base's constructor -- is one too, down the chain:
    // SexyApp's, called by WinTwistApp's on its object, was taken for a destructor)
    for (bool grew = true; grew;) {
        grew = false;
        for (const Fn& f : fns_) {
            if (!built_on_new.contains(f.va)) continue;
            const auto* m = ir::get<ir::MethodDecl>(f.tree);
            const auto* p0 = m != nullptr && !m->params.empty() ? ir::get<ir::Param>(m->params[0]) : nullptr;
            if (p0 == nullptr || !p0->sym) continue;
            for (const Node* n : ir::walk(f.tree))
                if (const auto* c = ir::get<ir::Call>(n); c != nullptr && !c->args.empty()) {
                    const Node* x = strip(c->args[0]);
                    while (const auto* cs = ir::get<ir::Cast>(x)) x = strip(cs->x);
                    if (const auto* nm = ir::get<ir::Name>(x); nm != nullptr && nm->sym && nm->sym->name == p0->sym->name)
                        if (const auto v = callee(c->target); v && fn_at_.contains(*v) && !fns_[fn_at_.at(*v)].stores.empty() && built_on_new.insert(*v).second)
                            grew = true;
                }
        }
    }
    for (Fn& f : fns_) {
        if (f.stores.empty() || (f.role != Role::Free && !(f.role == Role::Virtual))) continue;
        // an inlined wrapper: a virtual function with stores and the flag test is the destructor itself
        Va ignore = 0;
        const bool wrapper = is_deleting_wrapper(f, ignore) || [&] {
            const auto* m = ir::get<ir::MethodDecl>(f.tree);
            for (Node* n : ir::walk(f.tree))
                if (const auto* i = ir::get<ir::If>(n)) {
                    const auto* b = ir::get<ir::Binary>(strip(i->cond));
                    if (m != nullptr && m->params.size() >= 2 && b != nullptr && b->op == "!=") {
                        const auto* a = ir::get<ir::Binary>(strip(b->left));
                        // (the flag's low bit, delete after destroying -- not a byte's test, a bool the function takes)
                        if (a != nullptr && a->op == "&" && is_name(a->left, ir::get<ir::Param>(m->params[1])->sym->name) && int_of(a->right) == 1) return true;
                    }
                }
            return false;
        }();
        const std::size_t first = f.stores.front(), last = f.stores.back();
        auto chain = [&](std::size_t derived, std::size_t base) {
            for (std::optional<std::size_t> at = derived; at; at = classes_[*at].base)
                if (*at == base) return true;
            return false;
        };
        bool ok = true;
        for (const std::size_t s : f.stores)
            if (!chain(f.stores.front() == last ? last : (wrapper || dtors.contains(f.va) ? first : last), s)) ok = false;
        if (!ok) continue;
        // (a destructor is given nothing but its object -- and, inlined in its deleting wrapper, the flag: one that reads more is not one)
        const bool reads_more = [&] {
            const auto* m = ir::get<ir::MethodDecl>(f.tree);
            if (m == nullptr) return false;
            for (std::size_t i = wrapper ? 2 : 1; i < m->params.size(); ++i) {
                const std::string& pn = ir::get<ir::Param>(m->params[i])->sym->name;
                for (Node* n : ir::walk(f.tree))
                    if (is_name(n, pn)) return true;
            }
            return false;
        }();
        if ((wrapper || dtors.contains(f.va)) && !reads_more && !built_on_new.contains(f.va)) {
            f.role = Role::Dtor;
            f.cls = first;
        } else if (f.role == Role::Free) {
            // a constructor returns its object; a destructor does not (what it returns is what a call left in EAX, not the object)
            bool returns_this = false;
            const auto* method = ir::get<ir::MethodDecl>(f.tree);
            const ir::Param* self = method != nullptr && !method->params.empty() ? ir::get<ir::Param>(method->params[0]) : nullptr;
            for (Node* n : ir::walk(f.tree))
                if (const auto* r = ir::get<ir::Return>(n); r != nullptr && r->expr != nullptr) {
                    const Node* e = strip(r->expr);
                    while (const auto* c = ir::get<ir::Cast>(e)) e = strip(c->x);   // (the object, as a number or another pointer)
                    if (self == nullptr || !self->sym || is_name(e, self->sym->name)) returns_this = true;
                }
            f.cls = last;
            f.role = returns_this || reads_more || given_more.contains(f.va) || built_on_new.contains(f.va) ? Role::Ctor : Role::Dtor;   // (one given more than its object is built from it: a constructor whose return the engine did not see)
            if (f.role == Role::Dtor) f.cls = first;
        }
    }
}

std::optional<std::size_t> Recoverer::class_named(const std::string& decorated) const {
    const auto it = by_decorated_.find(decorated);
    if (it == by_decorated_.end()) return std::nullopt;
    return it->second;
}

// ---------------------------------------------------------------------------------------------------------------- data

std::optional<std::string> Recoverer::c_string_at(std::uint64_t va) const {
    if (in_.image == nullptr || va < base_) return std::nullopt;
    const std::uint64_t rva = va - base_;
    for (const formats::pe::Section& s : in_.image->sections()) {
        if (s.is_code() || rva < s.virtual_address || rva >= std::uint64_t{s.virtual_address} + s.raw_size) continue;
        const ByteView d = in_.image->section_data(s);
        std::size_t at = static_cast<std::size_t>(rva - s.virtual_address);
        std::string out;
        for (; at < d.size(); ++at) {
            const std::uint8_t c = d[at];
            if (c == 0) return out.empty() ? std::nullopt : std::optional<std::string>(out);
            if (c < 0x20 && c != '\n' && c != '\t' && c != '\r') return std::nullopt;
            if (c >= 0x7f) return std::nullopt;
            out.push_back(static_cast<char>(c));
            if (out.size() > 1024) return std::nullopt;
        }
        return std::nullopt;
    }
    return std::nullopt;
}

std::string Recoverer::class_at_descriptor(std::uint64_t va) const {
    if (in_.image == nullptr || va < base_) return {};
    const std::uint64_t rva = va - base_ + (pointer_ == 8 ? 16 : 8);
    for (const formats::pe::Section& s : in_.image->sections()) {
        if (s.is_code() || rva < s.virtual_address || rva >= std::uint64_t{s.virtual_address} + s.raw_size) continue;
        const ByteView d = in_.image->section_data(s);
        std::string out;
        for (std::size_t at = static_cast<std::size_t>(rva - s.virtual_address); at < d.size() && d[at] != 0 && out.size() < 512; ++at) out.push_back(static_cast<char>(d[at]));
        return out;
    }
    return {};
}

// The import a `jmp [slot]` at this address goes to; empty: something else is there. A compiler of before 1998 makes no such jump of a function that
// calls an import with its own arguments, so it is the linker's stub.
std::string Recoverer::linker_stub(Va va) const {
    if (pointer_ != 4 || in_.image == nullptr || in_.import_slots == nullptr || static_cast<std::uint64_t>(va) < base_) return {};
    const std::uint64_t rva = static_cast<std::uint64_t>(va) - base_;
    constexpr std::size_t kStub = 6;
    for (const formats::pe::Section& s : in_.image->sections()) {
        if (!s.is_code() || rva < s.virtual_address) continue;
        const ByteView d = in_.image->section_data(s);
        const std::size_t at = static_cast<std::size_t>(rva - s.virtual_address);
        if (at + kStub > d.size() || d[at] != 0xFF || d[at + 1] != 0x25) continue;
        std::uint32_t slot = 0;
        std::memcpy(&slot, d.data() + at + 2, sizeof slot);
        if (const auto it = in_.import_slots->find(static_cast<Va>(slot)); it != in_.import_slots->end()) return it->second;
    }
    return {};
}

Node* Recoverer::global_for(const std::string& name, const TypeP& type) {
    // `iRam00000001400051d0`: the address is the hex digits after "Ram"; one global to an address, whatever the letter that says its type
    const std::size_t at = name.find("Ram");
    if (at == std::string::npos) return nullptr;
    const std::string hex = name.substr(at + 3);
    if (hex.empty() || hex.find_first_not_of("0123456789abcdef") != std::string::npos) return nullptr;
    const auto va = text::parse_int<std::uint64_t>(hex, 16);
    if (!va) return nullptr;
    // (an import's slot, read as a number: the address of what the program imports, by its name -- MFC's CRuntimeClass that a class hands out)
    if (in_.import_slots != nullptr)
        if (const auto it = in_.import_slots->find(static_cast<Va>(*va)); it != in_.import_slots->end())
            return mk_.cast(mk_.name(ir::make_sym(ir::SymKind::Function, it->second, std::nullopt, true), ir::any_type()), type ? type : ir::class_type(pointer_ == 8 ? "int8" : "int4"));
    const std::string key = std::format("g{:x}", *va);
    if (const auto it = global_syms_.find(key); it != global_syms_.end()) return mk_.name(it->second, it->second->type);
    if (const auto* vec = type ? std::get_if<ir::ArrayType>(&type->body) : nullptr; vec != nullptr && vec->count && (*vec->count == 16 || *vec->count == 32) && vec->elem) {   // (a constant of a vector register: its bytes, all of them)
        const std::uint64_t n = *vec->count;
        std::vector<std::uint8_t> raw(n, 0);
        if (in_.image != nullptr && *va >= base_) {
            const std::uint64_t rva = *va - base_;
            for (const formats::pe::Section& s : in_.image->sections()) {
                if (s.is_code() || rva < s.virtual_address || rva >= std::uint64_t{s.virtual_address} + s.virtual_size) continue;
                const ByteView d = in_.image->section_data(s);
                const std::size_t off = static_cast<std::size_t>(rva - s.virtual_address);
                for (std::size_t k = 0; k < n && off + k < d.size(); ++k) raw[k] = d[off + k];
            }
        }
        ir::SymP sym = ir::make_sym(ir::SymKind::Global, key, std::nullopt, true, type);
        global_syms_[key] = sym;
        ir::FieldDecl f;
        f.sym = sym;
        f.type = type;
        ir::NewArray words;   // (as 8-byte words, the first the lowest)
        words.elem = ir::class_type("uint8");
        for (std::size_t w = 0; w < n / 8; ++w) {
            std::uint64_t v = 0;
            for (std::size_t k = 0; k < 8; ++k) v |= std::uint64_t{raw[w * 8 + k]} << (8 * k);
            ir::Lit l;
            l.value = static_cast<std::int64_t>(v);
            words.init.push_back(mk_.make(std::move(l), ir::class_type("uint8")));
        }
        f.init = mk_.make(std::move(words), type);
        global_order_.push_back(mk_.make(std::move(f)));
        return mk_.name(sym, type);
    }
    const std::int64_t bytes = std::max<std::int64_t>(1, scalar_bytes(type) == 0 ? pointer_ : scalar_bytes(type));
    // the value the image starts it with
    std::uint64_t value = 0;
    if (in_.image != nullptr && *va >= base_) {
        const std::uint64_t rva = *va - base_;
        for (const formats::pe::Section& s : in_.image->sections()) {
            if (s.is_code() || rva < s.virtual_address || rva >= std::uint64_t{s.virtual_address} + s.virtual_size) continue;
            const ByteView d = in_.image->section_data(s);
            const std::size_t off = static_cast<std::size_t>(rva - s.virtual_address);
            for (std::int64_t k = 0; k < bytes && off + static_cast<std::size_t>(k) < d.size() && k < 8; ++k) value |= std::uint64_t{d[off + static_cast<std::size_t>(k)]} << (8 * k);
        }
    }
    const bool flt = is_float(type) && !ptr_of(type);
    const TypeP t = scalar_of(bytes, flt);
    ir::SymP sym = ir::make_sym(ir::SymKind::Global, key, std::nullopt, true, t);
    global_syms_[key] = sym;
    ir::FieldDecl f;
    f.sym = sym;
    f.type = t;
    if (in_block(*va)) {   // (a place in the program's data block: named, at its offset, with the bytes the block starts with)
        f.mods.push_back(std::format("at:{}:{:x}", block_sym_->name, *va - block_lo_));
        global_order_.push_back(mk_.make(std::move(f)));
        return mk_.name(sym, t);
    }
    ir::Lit l;
    if (flt) {
        double d = 0;
        if (bytes == 8) {
            std::memcpy(&d, &value, 8);
        } else {
            float fl;
            const std::uint32_t v32 = static_cast<std::uint32_t>(value);
            std::memcpy(&fl, &v32, 4);
            d = fl;
        }
        l.value = d;
    } else {
        l.value = static_cast<std::int64_t>(value);
    }
    f.init = mk_.make(std::move(l), t);
    global_order_.push_back(mk_.make(std::move(f)));
    return mk_.name(sym, t);
}

// `??_L(array, size, count, constructor, destructor)` (the `eh vector constructor iterator`) and `??_M(array, size, count,
// destructor)` (its destructor's): the loop they are, calling the program's function on each element -- the constructor first to
// last, the destructor last to first. The function is handed to the runtime as a number, and it takes the element in ECX: written
// so, the call is the direct call it is.
Node* Recoverer::array_loop(Node* n) {
    const auto* es = ir::get<ir::ExprStmt>(n);
    if (es == nullptr || in_.identified == nullptr) return nullptr;
    const auto* call = ir::get<ir::Call>(strip(es->expr));
    if (call == nullptr) return nullptr;
    const auto at = callee(call->target);
    const auto id = at ? in_.identified->find(*at) : in_.identified->end();
    if (id == in_.identified->end()) return nullptr;
    const bool construct = id->second.starts_with("??_L@"), destroy = id->second.starts_with("??_M@");
    if (!(construct || destroy) || call->args.size() < 4) return nullptr;
    const auto fn_va = int_of(strip(call->args[3]));
    const auto fn = fn_va ? fn_at_.find(static_cast<Va>(*fn_va)) : fn_at_.end();
    if (env::get("CB_CPP_L2_TRACE").value_or("") == "5")
        std::fprintf(stderr, "cpp_l2: array loop %s, %zu arguments, function %s%s\n", id->second.c_str(), call->args.size(),
                     fn_va ? std::format("{:#x}", *fn_va).c_str() : "(not a number)", fn == fn_at_.end() ? ", not a function here" : "");
    if (fn == fn_at_.end()) return nullptr;
    const auto* m = ir::get<ir::MethodDecl>(fns_[fn->second].tree);
    if (m == nullptr || !m->sym) return nullptr;
    const TypeP word = scalar_of(4, false), byte = scalar_of(1, false);
    static int serial = 0;
    ir::SymP i = ir::make_sym(ir::SymKind::Local, "element" + std::to_string(serial++), std::nullopt, false, word);
    const auto i_name = [&] { return mk_.name(i, word); };
    Node* place = mk_.binary("+", mk_.cast(call->args[0], ir::pointer_to(byte)), mk_.binary("*", i_name(), call->args[1], word), ir::pointer_to(byte));
    const auto* p0 = m->params.empty() ? nullptr : ir::get<ir::Param>(m->params[0]);
    ir::Call each;
    each.target = mk_.name(m->sym, m->sym->type);
    each.args.push_back(mk_.cast(place, p0 != nullptr && p0->sym && p0->sym->type ? p0->sym->type : ir::pointer_to(byte)));
    ir::ExprStmt body;
    body.expr = mk_.make(std::move(each), word);
    ir::For loop;   // (its counter declared before it, in a block of their own: `{ element = 0; for (; element < count; ...) }`)
    ir::Local local;
    local.sym = i;
    local.type = word;
    local.init = construct ? mk_.lit(0, word) : mk_.binary("-", call->args[2], mk_.lit(1, word), word);
    loop.cond = construct ? mk_.binary("<", i_name(), call->args[2], ir::class_type("bool")) : mk_.binary(">=", i_name(), mk_.lit(0, word), ir::class_type("bool"));
    ir::Assign step;
    step.target = i_name();
    step.value = mk_.binary(construct ? "+" : "-", i_name(), mk_.lit(1, word), word);
    loop.update.push_back(mk_.make(std::move(step), word));
    loop.body = mk_.make(std::move(body));
    ir::Block both;
    both.stmts.push_back(mk_.make(std::move(local)));
    both.stmts.push_back(mk_.make(std::move(loop)));
    return mk_.make(std::move(both));
}

Node* Recoverer::block_decl() {
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(block_hi_ - block_lo_), 0);
    for (const formats::pe::Section& s : in_.image->sections()) {
        const std::uint64_t at = base_ + s.virtual_address;
        if (s.is_code() || at < block_lo_ || at >= block_hi_) continue;
        const ByteView d = in_.image->section_data(s);
        const std::size_t n = std::min<std::size_t>({d.size(), s.virtual_size, static_cast<std::size_t>(block_hi_ - at)});
        std::memcpy(bytes.data() + (at - block_lo_), d.data(), n);
    }
    std::size_t words = (bytes.size() + 3) / 4, last = 0;
    bytes.resize(words * 4, 0);
    for (std::size_t w = 0; w < words; ++w)
        if (bytes[w * 4] | bytes[w * 4 + 1] | bytes[w * 4 + 2] | bytes[w * 4 + 3]) last = w + 1;
    const TypeP word = scalar_of(4, false);
    ir::FieldDecl f;
    f.sym = block_sym_;
    f.type = ir::make_type(ir::ArrayType{.elem = word, .count = words});
    ir::NewArray init;   // (the words the image gives; the rest, the zeros of the uninitialized data, the language's)
    init.elem = word;
    for (std::size_t w = 0; w < last; ++w) {
        std::uint32_t v = 0;
        std::memcpy(&v, bytes.data() + w * 4, 4);
        init.init.push_back(mk_.lit(static_cast<std::int64_t>(v), word));
    }
    f.init = mk_.make(std::move(init), f.type);
    f.mods.push_back(std::format("block:{:x}", block_lo_));
    return mk_.make(std::move(f));
}

Node* Recoverer::block_place(std::uint64_t va, const TypeP& type) {
    // the global at that address when there is one (&gXXXX), else the block's byte at that offset
    const TypeP want = type ? type : ir::pointer_to(scalar_of(1, false));
    if (const auto it = global_syms_.find(std::format("data_{:x}", va)); it != global_syms_.end() && !std::holds_alternative<ir::ArrayType>(it->second->type->body))   // (an object)
        return mk_.cast(mk_.unary("&", mk_.name(it->second, it->second->type), ir::pointer_to(it->second->type)), want);
    if (const auto it = global_syms_.find(std::format("g{:x}", va)); it != global_syms_.end())
        return mk_.cast(mk_.unary("&", mk_.name(it->second, it->second->type), ir::pointer_to(it->second->type)), want);
    const TypeP byte = scalar_of(1, false);
    if (of_the_time_) {   // (by a name of its own: a compiler of that time works "block + offset" out in two steps where the original named the thing)
        const std::string key = std::format("data_{:x}", va);
        auto it = global_syms_.find(key);
        if (it == global_syms_.end()) {
            ir::FieldDecl f;
            f.sym = ir::make_sym(ir::SymKind::Global, key, std::nullopt, true, ir::make_type(ir::ArrayType{.elem = byte}));
            f.type = f.sym->type;
            f.mods.push_back(std::format("at:{}:{:x}", block_sym_->name, va - block_lo_));
            it = global_syms_.emplace(key, f.sym).first;
            global_order_.push_back(mk_.make(std::move(f)));
        }
        return mk_.cast(mk_.name(it->second, it->second->type), want);
    }
    Node* base = mk_.cast(mk_.name(block_sym_, block_sym_->type), ir::pointer_to(byte));
    return mk_.cast(mk_.binary("+", base, mk_.lit(static_cast<std::int64_t>(va - block_lo_)), ir::pointer_to(byte)), want);
}

// A constant that is the address of a string in the image: the string.
Node* Recoverer::string_or_global(Node* n) {
    if (const auto* l = ir::get<ir::Lit>(n)) {
        const auto v = int_of(n);
        if (v && static_cast<std::uint64_t>(*v) >= base_ + 0x1000 && std::holds_alternative<std::int64_t>(l->value) | std::holds_alternative<std::uint64_t>(l->value) &&
            !(n->type && is_float(n->type)))   // (a number the slot holds as a float is no string's address: the CRT's pow keeps "-NAN"'s in a double's slot)
            if (const auto s = c_string_at(static_cast<std::uint64_t>(*v))) {
                Node* lit = mk_.str(*s);
                return n->type && !ptr_of(n->type) ? mk_.cast(lit, n->type) : lit;
            }
    }
    if (const auto* nm = ir::get<ir::Name>(n); nm != nullptr && nm->sym && (nm->sym->kind == ir::SymKind::Global || nm->sym->kind == ir::SymKind::Local) &&
                                              nm->sym->name.find("Ram0") != std::string::npos)
        return global_for(nm->sym->name, n->type ? n->type : nm->sym->type);
    return nullptr;
}

// ---------------------------------------------------------------------------------------------------------------- rewriting

// A virtual method's first stack parameter that is no object: the method never names ECX, and every use of the parameter is an
// argument some function of the program takes as a number (SexyAppBase's at 0x4a09d0 gives it to tolower). Its object is in ECX, unused.
bool Recoverer::first_is_a_number(const Fn& f) const {
    const auto* m = ir::get<ir::MethodDecl>(f.tree);
    const auto* p0 = m == nullptr || m->params.empty() ? nullptr : ir::get<ir::Param>(m->params[0]);
    if (env::get("CB_CPP_L2_TRACE").value_or("") == "4")
        std::fprintf(stderr, "cpp_l2: first_is_a_number? %s p0=%s\n", f.name.c_str(), p0 != nullptr && p0->sym ? p0->sym->name.c_str() : "-");
    if (p0 == nullptr || !p0->sym || p0->sym->name == "in_ECX" || p0->sym->name == "this") return false;
    const std::string& name = p0->sym->name;
    std::size_t uses = 0, as_number = 0;
    for (Node* n : ir::walk(f.tree)) {
        if (const auto* nm = ir::get<ir::Name>(n); nm != nullptr && nm->sym) {
            if (nm->sym->name == "in_ECX") return false;
            if (nm->sym->name == name) ++uses;
        }
        const auto* c = ir::get<ir::Call>(n);
        if (c == nullptr) continue;
        const auto v = callee(c->target);
        const auto it = v ? fn_at_.find(*v) : fn_at_.end();
        const auto* cm = it != fn_at_.end() ? ir::get<ir::MethodDecl>(fns_[it->second].tree) : nullptr;
        // (the C library's functions of numbers alone, by the name the module or the engine gives them)
        static const std::set<std::string> of_numbers = {"tolower", "toupper", "_tolower", "_toupper", "abs", "labs", "isalpha", "isdigit",
                                                         "isspace", "isupper", "islower", "isalnum", "isxdigit", "ispunct", "isprint", "putchar"};
        std::string cname;
        if (it != fn_at_.end()) cname = !fns_[it->second].thunk_to.empty() ? fns_[it->second].thunk_to : fns_[it->second].name;
        else if (v)
            if (const auto nit = in_.names->find(*v); nit != in_.names->end()) cname = nit->second;
        if (cname.empty())
            if (const auto* tn = ir::get<ir::Name>(c->target); tn != nullptr && tn->sym) cname = tn->sym->name;
        const bool library_number = of_numbers.contains(cname);
        for (std::size_t i = 0; i < c->args.size(); ++i) {
            const Node* a = strip(c->args[i]);
            while (const auto* cs = ir::get<ir::Cast>(a)) a = strip(cs->x);
            if (!is_name(a, name)) continue;
            const auto* cp = cm != nullptr && i < cm->params.size() ? ir::get<ir::Param>(cm->params[i]) : nullptr;
            const TypeP t = cp != nullptr && cp->sym ? cp->sym->type : TypeP();
            if (library_number || (t && !ptr_of(t) && scalar_bytes(t) > 0 && !std::holds_alternative<ir::RecordType>(t->body))) ++as_number;
        }
    }
    if (env::get("CB_CPP_L2_TRACE").value_or("") == "4")
        std::fprintf(stderr, "cpp_l2: first_is_a_number %s p0=%s uses=%zu as_number=%zu\n", f.name.c_str(), name.c_str(), uses, as_number);
    return uses > 0 && uses == as_number;
}

Node* Recoverer::raw_access(std::int64_t off, const TypeP& type) {
    Node* bytes = mk_.cast(make_this(), ir::pointer_to(ir::class_type("uint1")));
    Node* at = off == 0 ? bytes : mk_.binary("+", bytes, mk_.lit(off), ir::pointer_to(ir::class_type("uint1")));
    return mk_.unary("*", mk_.cast(at, ir::pointer_to(type)), type);
}

// The member of the class at `off`, read as `type`: declared on first use (a table pointer is no member).
Node* Recoverer::field_access(Ctx& c, std::int64_t off, const TypeP& type, bool vptr_ok) {
    const std::int64_t bytes = ptr_of(type) ? pointer_ : scalar_bytes(type);
    if ((off < pointer_ && !c.cls->plain) || off < 0 || bytes == 0 || (bytes > 8)) {
        (void)vptr_ok;
        return raw_access(off, type);
    }
    // which class owns it: a base the class is laid over, else this class
    std::size_t owner = static_cast<std::size_t>(c.cls - classes_.data());
    std::int64_t rel = off;
    for (const auto& [b, mdisp] : c.cls->secondary)   // (a base's place reaches as far as the fields its own functions use: an interface -- a listener, its table only -- holds none)
        if (off >= mdisp && (off - mdisp < pointer_ || (!classes_[b].fields.empty() && off - mdisp <= classes_[b].fields.rbegin()->first))) {
            owner = b;
            rel = off - mdisp;
        }
    if (rel < pointer_ && !c.cls->plain) {   // the table pointer of a base's sub-object
        ir::SymP at = ir::make_sym(ir::SymKind::Field, "f_0", std::string("?vptr2"), false, ir::class_type("xunknown8"));
        at->index = static_cast<std::int32_t>(off);   // (where the base's table pointer is, for a use of it that stays)
        return mk_.select(make_this(), at, ir::class_type("xunknown8"));
    }
    Cls& k = classes_[owner];
    const bool flt = is_float(type);
    Field& f = k.fields[rel];
    if (!f.sym) {
        f.offset = rel;
        f.bytes = bytes;
        f.is_float = flt;
        f.type = scalar_of(bytes, flt);
        f.sym = ir::make_sym(ir::SymKind::Field, std::format("f_{:x}", rel), k.cpp, false, f.type);
        f.sym->index = static_cast<std::int32_t>(rel);
    } else if (f.bytes != bytes || f.is_float != flt) {
        return raw_access(off, type);
    }
    return mk_.select(make_this(), f.sym, f.type);
}

std::optional<std::pair<std::int64_t, TypeP>> Recoverer::this_offset(Node* lv, Ctx& c) {
    lv = strip(lv);
    const std::string pname = c.this_sym->name;
    const auto isthis = [&](const Node* x) {
        const auto* nm = ir::get<ir::Name>(strip(x));
        return nm != nullptr && nm->sym && (nm->sym->name == pname || c.aliases.contains(nm->sym->name));
    };
    if (const auto* sel = ir::get<ir::Select>(lv)) {
        // (`this[k].f`: a place k objects on, of the size the program's structure has -- Mandala's `this[1].field_0x14`)
        if (const auto* ix = ir::get<ir::Index>(strip(sel->obj)); ix != nullptr && isthis(ix->arr) && sel->sym) {
            const std::vector<Node*> idx = ir::statements(ix->index);
            const auto* nm = ir::get<ir::Name>(strip(ix->arr));
            const auto* pt = nm != nullptr && nm->sym ? ptr_of(nm->sym->type ? nm->sym->type : strip(ix->arr)->type) : nullptr;
            const auto* r = pt != nullptr && pt->to ? std::get_if<ir::RecordType>(&pt->to->body) : nullptr;
            const auto k = idx.size() == 1 ? int_of(idx[0]) : std::nullopt;
            if (r != nullptr && r->size > 0 && k)
                for (const ir::RecordField& f : r->fields)
                    if (f.name == sel->sym->name) {
                        const auto* sp = ptr_of(lv->type);
                        return std::make_pair(*k * static_cast<std::int64_t>(r->size) + static_cast<std::int64_t>(f.offset), sp && sp->to ? sp->to : f.type);
                    }
            if (r != nullptr && r->size > 0 && k && sel->sym->name.starts_with("field_0x")) {   // (a place the structure does not list: its name says where)
                char* end = nullptr;
                const auto off = std::strtoll(sel->sym->name.c_str() + 8, &end, 16);
                if (end != nullptr && *end == '\0') return std::make_pair(*k * static_cast<std::int64_t>(r->size) + off, lv->type ? lv->type : ir::class_type("xunknown4"));
            }
        }
        const auto* u = ir::get<ir::Unary>(strip(sel->obj));
        if (u != nullptr && u->op == "*" && isthis(u->x) && sel->sym) {
            const auto* nm = ir::get<ir::Name>(strip(u->x));
            const auto* pt = ptr_of(nm->sym->type ? nm->sym->type : strip(u->x)->type);
            const TypeP rec = pt ? pt->to : TypeP();
            if (rec)
                if (const auto* r = std::get_if<ir::RecordType>(&rec->body))
                    for (const ir::RecordField& f : r->fields)
                        if (f.name == sel->sym->name) {
                            // the type the access has: the Select's pointer type's target
                            const auto* sp = ptr_of(lv->type);
                            return std::make_pair(static_cast<std::int64_t>(f.offset), sp && sp->to ? sp->to : f.type);
                        }
        }
        return std::nullopt;
    }
    // the pointer's own element size: `p[4]` and `*(p + 4)` of a pointer to words are 16 bytes in
    const auto element_bytes = [&](const Node* name) -> std::int64_t {
        const auto* nm = ir::get<ir::Name>(name);
        const auto* pt = nm != nullptr && nm->sym ? ptr_of(c.this_type ? c.this_type : nm->sym->type) : nullptr;
        const std::int64_t b = pt != nullptr ? scalar_bytes(pt->to) : 0;
        return b > 0 && !(pt->to && std::holds_alternative<ir::RecordType>(pt->to->body)) ? b : 1;
    };
    if (const auto* ix = ir::get<ir::Index>(lv); ix != nullptr && isthis(ix->arr)) {
        const std::vector<Node*> idx = ir::statements(ix->index);
        const auto* nm = ir::get<ir::Name>(strip(ix->arr));
        const auto* pt = nm != nullptr && nm->sym ? ptr_of(c.this_type ? c.this_type : nm->sym->type) : nullptr;
        if (idx.size() == 1 && pt != nullptr && pt->to)
            if (const auto k = int_of(idx[0])) return std::make_pair(*k * element_bytes(strip(ix->arr)), pt->to);
    }
    if (const auto* u = ir::get<ir::Unary>(lv); u != nullptr && u->op == "*" && !u->postfix) {
        Node* addr = strip(u->x);
        const TypeP at = lv->type;
        if (const auto* b = ir::get<ir::Binary>(addr); b != nullptr && b->op == "+" && isthis(b->left) && element_bytes(strip(b->left)) > 1)
            if (const auto k = int_of(b->right)) return std::make_pair(*k * element_bytes(strip(b->left)), at ? at : ir::class_type("xunknown4"));
        if (isthis(addr)) return std::make_pair(std::int64_t{0}, at ? at : ir::class_type("xunknown8"));
        if (const auto* cs = ir::get<ir::Cast>(addr)) {
            Node* inner = strip(cs->x);
            const auto* pt = ptr_of(addr->type);
            const TypeP target = pt ? pt->to : at;
            if (isthis(inner)) return std::make_pair(std::int64_t{0}, target);
            if (const auto* b = ir::get<ir::Binary>(inner); b != nullptr && b->op == "+" && isthis(b->left))
                if (const auto k = int_of(b->right)) return std::make_pair(*k, target);
        }
    }
    return std::nullopt;
}

Node* Recoverer::this_access(Node* n, Ctx& c) {
    if (c.this_sym == nullptr) return nullptr;
    // (`&self->field_0x104` in a class without a table: a place no structure names, so the byte there and no member)
    if (const auto* sel = ir::get<ir::Select>(strip(n)); sel != nullptr && c.cls->plain && sel->sym && sel->sym->name.starts_with("field_0x"))
        if (const auto* u = ir::get<ir::Unary>(strip(sel->obj)); u != nullptr && u->op == "*" && !u->postfix)
            if (const auto at = this_offset(strip(sel->obj), c); at && at->first == 0) {
                char* end = nullptr;
                const auto off = std::strtoll(sel->sym->name.c_str() + 8, &end, 16);
                if (end != nullptr && *end == '\0') return raw_access(off, ir::class_type("uint1"));
            }
    const auto r = this_offset(n, c);
    if (!r) return nullptr;
    const auto& [off, type] = *r;
    if (off < pointer_ && !c.cls->plain) {   // the table pointer: a store of it is dropped with its statement (a class without a table has a member there)
        if (!vptr_sym_) vptr_sym_ = ir::make_sym(ir::SymKind::Field, "f_0", std::string("?vptr"), false, ir::class_type("xunknown8"));
        return mk_.select(make_this(), vptr_sym_, ir::class_type("xunknown8"));
    }
    TypeP t = type ? type : n->type;
    Node* out = field_access(c, off, t, false);
    return out;
}

Node* Recoverer::pre(Node* n, Ctx& c) {
    if (auto* call = ir::get<ir::Call>(n)) {
        if (Node* v = virtual_call(n, c)) return v;
        // the runtime's dynamic_cast: its arguments name the two classes by their type descriptors (read before they look like strings)
        const auto* nm = call->target != nullptr ? ir::get<ir::Name>(strip(call->target)) : nullptr;
        if (nm != nullptr && nm->sym && call->args.size() >= 4) {
            std::string name = nm->sym->name;
            if (const auto v = callee(call->target))
                if (const auto it = fn_at_.find(*v); it != fn_at_.end() && !fns_[it->second].thunk_to.empty()) name = fns_[it->second].thunk_to;
            if (name == "__RTDynamicCast") {
                const auto src = int_of(call->args[2]);
                const auto dst = int_of(call->args[3]);
                if (src && dst) {
                    const auto sc = class_named(class_at_descriptor(static_cast<std::uint64_t>(*src)));
                    const auto dc = class_named(class_at_descriptor(static_cast<std::uint64_t>(*dst)));
                    if (sc && dc) {
                        Node* obj = call->args[0];
                        ir::Cast out;
                        out.conv = ir::ConvKind::TryCast;
                        out.x = mk_.cast(obj, class_ptr(*sc));
                        return mk_.make(std::move(out), class_ptr(*dc));
                    }
                }
            }
        }
    }
    return nullptr;
}

// `(*(*(fnptr *)((*obj) + off)))(obj, args)`: the call through the table of the object (slot off / pointer) -- a virtual call.
static std::string shape(const Node* n, int depth) {
    if (n == nullptr) return "-";
    std::string out(ir::kind_name(*n));
    if (const auto* nm = ir::get<ir::Name>(n); nm != nullptr && nm->sym) out += ":" + nm->sym->name + "/" + std::string(ir::to_text(nm->sym->kind));
    if (const auto* cl = ir::get<ir::Call>(n); cl != nullptr && cl->sym) out += "[sym " + cl->sym->name + "/" + std::string(ir::to_text(cl->sym->kind)) + "]";
    if (const auto* u = ir::get<ir::Unary>(n)) out += u->op;
    if (const auto* b = ir::get<ir::Binary>(n)) out += b->op;
    if (const auto* l = ir::get<ir::Lit>(n); l != nullptr && n->type) out += ":" + std::string(ir::to_text(*n->type));
    if (depth > 4) return out;
    std::string kids;
    for (const Node* k : ir::children(*n)) kids += (kids.empty() ? "" : ",") + shape(k, depth + 1);
    return kids.empty() ? out : out + "(" + kids + ")";
}

// The same value, as the decompiler wrote it twice.
static bool same_value(const Node* a, const Node* b) {
    a = strip(a), b = strip(b);
    while (const auto* cs = ir::get<ir::Cast>(a)) a = strip(cs->x);
    while (const auto* cs = ir::get<ir::Cast>(b)) b = strip(cs->x);
    if (a == nullptr || b == nullptr || ir::kind_name(*a) != ir::kind_name(*b)) return false;
    if (const auto* x = ir::get<ir::Name>(a)) {
        const auto* y = ir::get<ir::Name>(b);
        return x->sym && y->sym && x->sym->name == y->sym->name;
    }
    if (ir::is<ir::Lit>(a)) return int_of(a) && int_of(a) == int_of(b);
    if (const auto* x = ir::get<ir::Unary>(a); x != nullptr && (x->op != ir::get<ir::Unary>(b)->op || x->postfix != ir::get<ir::Unary>(b)->postfix)) return false;
    if (const auto* x = ir::get<ir::Binary>(a); x != nullptr && x->op != ir::get<ir::Binary>(b)->op) return false;
    if (const auto* x = ir::get<ir::Select>(a); x != nullptr && (!x->sym || !ir::get<ir::Select>(b)->sym || x->sym->name != ir::get<ir::Select>(b)->sym->name)) return false;
    const auto ka = ir::children(*a), kb = ir::children(*b);
    if (ka.size() != kb.size()) return false;
    for (std::size_t i = 0; i < ka.size(); ++i)
        if (!same_value(ka[i], kb[i])) return false;
    return !ka.empty();
}

// A 32-bit program pushes the first arguments of `f(obj->g(), a)` before it calls g: the decompiler shows them as g's too. They are f's: f is given them.
// What no call after is given is the call's own.
void Recoverer::note_passed_on(Node* tree, Ctx& c) const {
    if (pointer_ != 4) return;
    std::vector<const Node*> calls;   // (in the order they are made: a call's arguments before it)
    const std::function<void(const Node*)> visit = [&](const Node* n) {
        if (n == nullptr) return;
        for (const Node* k : ir::children(*n)) visit(k);
        if (ir::is<ir::Call>(n)) calls.push_back(n);
    };
    visit(tree);
    for (const Node* n : ir::walk(tree))
        if (const auto* e = ir::get<ir::ExprStmt>(n)) {
            const Node* x = strip(e->expr);
            while (const auto* cs = ir::get<ir::Cast>(x)) x = strip(cs->x);
            if (ir::is<ir::Call>(x)) c.alone.insert(x);
        }
    for (std::size_t i = 0; i + 1 < calls.size(); ++i) {
        const auto& mine = ir::get<ir::Call>(calls[i])->args;
        for (std::size_t j = i + 1; j < std::min(calls.size(), i + 4); ++j) {   // (other calls can come between: `f(g(), h(), a)`)
            const auto& next = ir::get<ir::Call>(calls[j])->args;
            std::size_t k = 0;
            const Node* target = ir::get<ir::Call>(calls[j])->target;
            if (const auto to = target != nullptr ? callee(target) : std::nullopt; to && fn_at_.contains(*to) && fns_[fn_at_.at(*to)].printf) {   // (the program's own printf shows what it was given by its text: the rest was pushed before)
                std::size_t takes = 1;
                const auto at = next.empty() ? std::nullopt : int_of(next[0]);
                const auto text = at ? c_string_at(static_cast<std::uint64_t>(*at)) : std::nullopt;
                for (std::size_t i2 = 0; text && i2 < text->size(); ++i2)
                    if ((*text)[i2] == '%') {
                        if (i2 + 1 < text->size() && (*text)[i2 + 1] == '%') ++i2;
                        else ++takes;
                    }
                c.left_for_printf.insert(calls[i]);
                std::size_t& most = c.passed_on[calls[i]];
                most = std::max(most, !text ? mine.size() : takes > next.size() ? takes - next.size() : 0);
                break;   // (what it lacks was pushed before it, and not for one after it)
            }
            while (k < mine.size() && k < next.size() && same_value(mine[mine.size() - 1 - k], next[next.size() - 1 - k])) ++k;
            std::size_t& most = c.passed_on[calls[i]];
            most = std::max(most, k);
        }
    }
}

Node* Recoverer::virtual_call(Node* n, Ctx& c) {
    auto* call = ir::get<ir::Call>(n);
    if (call == nullptr || call->target == nullptr) return nullptr;
    auto strip_casts = [&](const Node* x) {
        x = strip(x);
        while (const auto* cs = ir::get<ir::Cast>(x)) x = strip(cs->x);
        return const_cast<Node*>(x);
    };
    auto pure = [&](Node* x) {
        for (const Node* k : ir::walk(x))
            if (ir::is<ir::Call>(k) || ir::is<ir::Assign>(k)) return false;
            else if (const auto* u = ir::get<ir::Unary>(k); u != nullptr && (u->op == "++" || u->op == "--")) return false;
        return true;
    };
    auto make = [&](Node* obj, std::int64_t off) -> Node* {
        if (off < 0 || off % pointer_ != 0) return nullptr;
        const std::size_t slot = static_cast<std::size_t>(off / pointer_);
        const bool first_is_object = pointer_ == 8 && !call->args.empty();
        std::vector<Node*> rest;
        for (std::size_t i = first_is_object ? 1 : 0; i < call->args.size(); ++i) rest.push_back(call->args[i]);
        // the function's family: the object's class when the program showed it, else the family most classes declare at that slot
        std::optional<std::pair<std::size_t, std::size_t>> family;
        bool known = false;
        if (const auto* on = ir::get<ir::Name>(strip_casts(obj)); on != nullptr && on->sym)
            if (const auto it = c.local_class.find(on->sym->name); it != c.local_class.end() && slot < classes_[it->second].family.size()) {
                family = classes_[it->second].family[slot];
                known = true;
            }
        // (the function's own object: its class is the function's)
        if (!family && pointer_ == 4 && c.fn != nullptr && c.cls != nullptr && !c.cls->plain && !c.fn->this_cls && c.fn->role != Role::Free && slot < c.cls->family.size()) {
            const Node* o = strip_casts(obj);
            const auto* on = ir::get<ir::Name>(o);
            if (ir::is<ir::This>(o) || (on != nullptr && on->sym && c.this_sym && (on->sym->name == c.this_sym->name || c.aliases.contains(on->sym->name)))) {
                family = c.cls->family[slot];
                const auto fp = family_params_.find(*family);
                known = fp != family_params_.end() && rest.size() >= fp->second && (c.alone.contains(n) || !family_void_.contains(*family));   // (a value taken of one that gives none: as the program calls it)
            }
        }
        const bool certain = family.has_value();
        if (!family)
            if (const auto fs = slot_families_.find(slot); fs != slot_families_.end()) {
                std::size_t best = 0;
                for (const auto& fam : fs->second)
                    if (family_weight_[fam] > best) {
                        best = family_weight_[fam];
                        family = fam;
                    }
            }
        const bool dtor = family && dtor_family_.contains(*family);
        std::vector<std::pair<ir::SymP, Node*>> surplus;
        if (family && !dtor)
            if (const auto fp = family_params_.find(*family); fp != family_params_.end() && rest.size() > fp->second && pointer_ == 4 &&
                (certain || (c.passed_on.contains(n) && c.passed_on.at(n) >= rest.size() - fp->second))) {   // (a function of a class that is a guess: only what the next call takes)
                // (pushes that are the next call's: it has them -- else they are kept, at the time of this call, in locals)
                const bool next_has_them = c.passed_on.contains(n) && !c.left_for_printf.contains(n) && c.passed_on.at(n) >= rest.size() - fp->second;
                for (std::size_t i = fp->second; i < rest.size(); ++i) {
                    if (next_has_them && pure(rest[i])) continue;
                    TypeP t = type_hint(rest[i]);
                    ir::SymP tmp = ir::make_sym(ir::SymKind::Local, std::format("pushed_{}", c.temps.size()), std::nullopt, false, t);
                    c.temps.push_back(tmp);
                    rewrite(rest[i], c);   // (taken out of the call before its parts are rewritten: `self` is `this` in it too)
                    surplus.emplace_back(tmp, rest[i]);
                }
                rest.resize(fp->second);
            }
        const auto keep_surplus = [&](Node* made) {
            if (!surplus.empty()) c.surplus_of[made] = std::move(surplus);
            return made;
        };
        if (known && !dtor) {   // a call of the function by name: the object as the class that introduced it
            ir::Call m;
            m.target = mk_.cast(obj, class_ptr(family->first));
            m.sym = ir::make_sym(ir::SymKind::Method, member_name(*family), classes_[family->first].cpp, false);
            m.args = rest;
            m.form = ir::CallForm::Virtual;
            return keep_surplus(mk_.make(std::move(m), n->type));
        }
        ir::Call out;
        out.sym = ir::make_sym(ir::SymKind::Function, "cb_vcall", std::nullopt, true);
        used_helpers_.insert("vcall");
        out.args.push_back(first_is_object ? call->args[0] : mk_.cast(obj, ir::pointer_to(ir::void_type())));
        out.args.push_back(mk_.lit(static_cast<std::int64_t>(slot)));
        for (Node* a : rest) out.args.push_back(a);
        out.typeargs.push_back(n->type ? n->type : ir::void_type());
        return keep_surplus(mk_.make(std::move(out), n->type));
    };
    // the object a table belongs to: `*obj`, or a local that was given `*obj`
    auto table_of = [&](Node* t) -> Node* {
        t = strip_casts(t);
        if (const auto* tn = ir::get<ir::Name>(t); tn != nullptr && tn->sym)
            if (const auto it = c.tables.find(tn->sym->name); it != c.tables.end()) t = strip_casts(it->second);
        if (const auto* sel = ir::get<ir::Select>(t); sel != nullptr && sel->sym && sel->sym->name == "f_0") {   // `obj->f_0`: the object's first word
            Node* o = strip_casts(sel->obj);
            if (const auto* du = ir::get<ir::Unary>(o); du != nullptr && du->op == "*" && !du->postfix) o = strip_casts(du->x);
            return o;
        }
        if (const auto* sel = ir::get<ir::Select>(t); pointer_ == 4 && sel != nullptr && sel->sym && sel->sym->name.starts_with("f_"))   // `obj->f_89c`: the first word of an object that obj holds there
            if (const auto at = text::parse_int<std::int64_t>(sel->sym->name.substr(2), 16); at && *at > 0) {
                Node* o = strip_casts(sel->obj);
                if (const auto* du = ir::get<ir::Unary>(o); du != nullptr && du->op == "*" && !du->postfix) o = strip_casts(du->x);
                const TypeP bytes = ir::pointer_to(ir::class_type("uint1"));
                return mk_.binary("+", mk_.cast(o, bytes), mk_.lit(*at), bytes);
            }
        if (const auto* ix = ir::get<ir::Index>(t); pointer_ == 4 && ix != nullptr && !ix->sym)   // `aiStack_28[0]`: of an object in the function's frame
            if (const auto* an = ir::get<ir::Name>(strip_casts(ix->arr)); an != nullptr && an->sym && an->sym->name.find("Stack_") != std::string::npos) return mk_.unary("&", t, ir::pointer_to(ir::void_type()));
        const auto* u = ir::get<ir::Unary>(t);
        return u != nullptr && u->op == "*" && !u->postfix ? strip_casts(u->x) : nullptr;
    };
    // a load of a function from a table: `*(table + offset)` -> (object, offset)
    auto slot_load = [&](Node* load) -> std::optional<std::pair<Node*, std::int64_t>> {
        // `table->f_8`: the table as a structure of the functions it holds, the field named by its offset
        if (const auto* sel = ir::get<ir::Select>(strip_casts(load)); sel != nullptr && sel->sym && sel->sym->name.starts_with("f_")) {
            const auto off = text::parse_int<std::int64_t>(sel->sym->name.substr(2), 16);
            Node* tbl = strip_casts(sel->obj);
            if (const auto* du = ir::get<ir::Unary>(tbl); du != nullptr && du->op == "*" && !du->postfix) tbl = strip_casts(du->x);
            if (off)
                if (Node* obj = table_of(tbl)) return std::make_pair(obj, *off);
            return std::nullopt;
        }
        // `((unsigned int *)*obj)[1]`: the table as an array of addresses
        if (const auto* ix = ir::get<ir::Index>(strip_casts(load)); pointer_ == 4 && ix != nullptr && !ix->sym) {
            const TypeP held = ix->arr->type;
            const auto* to = ptr_of(held);
            const std::vector<Node*> at = ir::statements(ix->index);
            const auto k = at.size() == 1 ? int_of(at[0]) : std::nullopt;
            Node* obj = k && to != nullptr && (ptr_of(to->to) != nullptr || scalar_bytes(to->to) == pointer_) ? table_of(ix->arr) : nullptr;
            return obj != nullptr ? std::optional(std::make_pair(obj, *k * pointer_)) : std::nullopt;
        }
        const auto* u = ir::get<ir::Unary>(strip_casts(load));
        if (u == nullptr || u->op != "*" || u->postfix) return std::nullopt;
        Node* addr = strip_casts(u->x);
        std::int64_t off = 0;
        Node* table = addr;
        if (const auto* b = ir::get<ir::Binary>(addr); b != nullptr && b->op == "+") {
            const auto k = int_of(b->right);
            if (!k) return std::nullopt;
            off = *k;
            table = b->left;
        }
        Node* obj = table_of(table);
        if (obj == nullptr) return std::nullopt;
        return std::make_pair(obj, off);
    };
    // a call through a local that holds a function of an object's table
    {
        Node* t = strip_casts(call->target);
        if (const auto* d0 = ir::get<ir::Unary>(t); d0 != nullptr && d0->op == "*" && !d0->postfix) t = strip_casts(d0->x);
        if (const auto* tn = ir::get<ir::Name>(t); tn != nullptr && tn->sym)
            if (const auto it = c.slots.find(tn->sym->name); it != c.slots.end())
                if (Node* v = make(it->second.first, it->second.second)) return v;
    }
    if (call->args.empty() && pointer_ == 8) return nullptr;
    // the call: the slot's function dereferenced (a function pointer's value), or the slot's function itself
    Node* target = strip_casts(call->target);
    std::optional<std::pair<Node*, std::int64_t>> found;
    if (const auto* d = ir::get<ir::Unary>(target); d != nullptr && d->op == "*" && !d->postfix) {
        found = slot_load(d->x);
        // (32-bit: a function out of memory is always written with that dereference, so without it this is no slot: `(*field)()` calls what the field holds)
        if (pointer_ == 8 && !found) found = slot_load(target);
    } else {
        found = slot_load(target);
    }
    if (!found) return nullptr;
    Node* obj = found->first;
    const auto* on = ir::get<ir::Name>(obj);
    bool same = pointer_ == 4 && pure(obj);
    if (!same && !call->args.empty()) {
        Node* first = strip_casts(call->args[0]);
        const auto* fnn = ir::get<ir::Name>(first);
        same = on != nullptr && fnn != nullptr && on->sym && fnn->sym && on->sym->name == fnn->sym->name;
    }
    if (!same) return nullptr;
    return make(obj, found->second);
}

// Calls the program makes of the runtime and of its own constructors.
Node* Recoverer::recognise_call(Node* n, Ctx& c) {
    auto* call = ir::get<ir::Call>(n);
    if (call == nullptr || call->target == nullptr) return nullptr;
    const auto* nm = ir::get<ir::Name>(strip(call->target));
    if (env::get("CB_CPP_L2_TRACE").value_or("") == "7") std::fprintf(stderr, "cpp_l2: target %s kind %d args %zu from %s\n", nm != nullptr && nm->sym ? nm->sym->name.c_str() : "?", nm != nullptr && nm->sym ? static_cast<int>(nm->sym->kind) : -1, call->args.size(), c.fn != nullptr ? c.fn->name.c_str() : "?");
    if (env::get("CB_CPP_L2_TRACE").value_or("") == "6" && nm != nullptr && nm->sym && nm->sym->name.find("_std_") != std::string::npos)
        std::fprintf(stderr, "cpp_l2: library call %s kind %d known %d\n", nm->sym->name.c_str(), static_cast<int>(nm->sym->kind), sanitized_va_.contains(nm->sym->name) ? 1 : 0);
    if (nm == nullptr || !nm->sym || nm->sym->kind != ir::SymKind::Function) return nullptr;
    std::string name = nm->sym->name;
    const auto va = callee(call->target);
    if (env::get("CB_CPP_L2_TRACE").value_or("") == "3")
        std::fprintf(stderr, "cpp_l2: call %s va=%llx thunk_to='%s'\n", name.c_str(), va ? static_cast<unsigned long long>(*va) : 0ull,
                     va && fn_at_.contains(*va) ? fns_[fn_at_.at(*va)].thunk_to.c_str() : "?");
    if (va)
        if (const auto it = fn_at_.find(*va); it != fn_at_.end() && fns_[it->second].name != name) {   // (a function the program has: by its own name)
            ir::SymP own = ir::make_sym(ir::SymKind::Function, fns_[it->second].name, std::nullopt, true);
            call->target = mk_.name(own, call->target->type);
            name = fns_[it->second].name;
        }
    if (va) {
        if (const auto it = in_.names->find(*va); it != in_.names->end() && !it->second.empty() && !fn_at_.contains(*va)) name = it->second;
    }
    auto rename = [&](const char* to) {
        call->target = nullptr;
        call->sym = ir::make_sym(ir::SymKind::Function, to, std::nullopt, true);
        return n;
    };
    if (va) {
        const auto it = fn_at_.find(*va);
        if (it != fn_at_.end() && !fns_[it->second].thunk_to.empty()) {
            ir::SymP renamed = ir::make_sym(ir::SymKind::Function, fns_[it->second].thunk_to, std::nullopt, true);
            call->target = mk_.name(renamed, call->target->type);
            name = fns_[it->second].thunk_to;
            if (name == "_purecall") return rename("_purecall");
        }
    }
    if (va && nm->sym->name.starts_with("func_0x") && !fn_at_.contains(*va) && env::get("CB_CPP_L2_TRACE").has_value())
        std::fprintf(stderr, "cpp_l2: unresolved %s named '%s'\n", nm->sym->name.c_str(), in_.names->contains(*va) ? in_.names->at(*va).c_str() : "-");
    auto sized = [&](Node* arg) { return mk_.cast(arg, ir::class_type("uint8")); };
    if (name.starts_with("??2@") || name.starts_with("__2_") || name == "operator new") {
        if (call->args.empty()) call->args.push_back(mk_.lit(0, ir::class_type("uint8")));   // (the size was in a register the engine lost track of: no size is known)
        if (!call->args.empty()) call->args[0] = sized(call->args[0]);
        if (call->args.size() > 1) call->args.resize(1);   // (the 32-bit one takes a second word: the caller's)
        const TypeP kept = n->type;
        rename("operator new");
        n->type = ir::pointer_to(ir::void_type());
        return kept && !ptr_of(kept) ? mk_.cast(n, kept) : nullptr;   // (the memory, as the number the program kept it as)
    }
    if (name.starts_with("??3@") || name.starts_with("__3_") || name == "operator delete") {
        if (!call->args.empty()) call->args[0] = mk_.cast(call->args[0], ir::pointer_to(ir::void_type()));
        if (call->args.size() > 1) call->args[1] = sized(call->args[1]);
        return rename("operator delete");
    }
    if (name.starts_with("??_U") || name.starts_with("__U_")) return rename("operator new[]");
    if (name.starts_with("??_V") || name.starts_with("__V_")) return rename("operator delete[]");
    if (name == "__RTDynamicCast" && call->args.size() >= 4) {
        const auto src = int_of(call->args[2]);
        const auto dst = int_of(call->args[3]);
        if (src && dst) {
            const auto s = class_named(class_at_descriptor(static_cast<std::uint64_t>(*src)));
            const auto d = class_named(class_at_descriptor(static_cast<std::uint64_t>(*dst)));
            if (s && d) {
                ir::Cast out;
                out.conv = ir::ConvKind::TryCast;
                out.x = mk_.cast(call->args[0], class_ptr(*s));
                return mk_.make(std::move(out), class_ptr(*d));
            }
        }
    }
    if (name == "_CxxThrowException" && call->args.size() >= 2)
        if (const auto ti = int_of(call->args[1]))
            if (const auto info = throw_info(static_cast<std::uint64_t>(*ti))) {   // `throw` of what the first argument points at, as the type its ThrowInfo says
                const TypeP t = exception_type(info->first, info->second);
                ir::ThrowExpr te;
                te.x = mk_.unary("*", mk_.cast(call->args[0], ir::pointer_to(t)), t);
                return mk_.make(std::move(te));
            }
    if (env::get("CB_CPP_L2_TRACE").value_or("") == "6" && va)
        std::fprintf(stderr, "cpp_l2: call %s va=%llx in functions %d names '%s'\n", name.c_str(), static_cast<unsigned long long>(*va), fn_at_.contains(*va) ? 1 : 0,
                     in_.names->contains(*va) ? in_.names->at(*va).c_str() : "-");
    if (in_.std_calls != nullptr && name.starts_with("_"))   // (a call the engine itself names as the library's: by that name)
        if (const auto how = [&] {
                auto found = std_by_id_.end();   // (a form for a constant argument first: the address of a string of the program, as against an object)
                for (std::size_t k = 0; k < call->args.size() && found == std_by_id_.end(); ++k)
                    if (is_constant(call->args[k]) || (ir::get<ir::Name>(strip(call->args[k])) != nullptr && ir::get<ir::Name>(strip(call->args[k]))->sym && c.once_constant.contains(ir::get<ir::Name>(strip(call->args[k]))->sym->name)))
                        found = std_by_id_.find(name + "|" + std::to_string(k));
                return found != std_by_id_.end() ? found : std_by_id_.find(name);
            }(); how != std_by_id_.end()) {
            ir::Call lib;
            lib.sym = ir::make_sym(ir::SymKind::Function, how->second, std::nullopt, true);
            lib.sym->flags.push_back("cpp-template");
            lib.args = call->args;
            ++stats_.std_calls;
            return mk_.make(std::move(lib), n->type);
        }
    if (va && in_.std_calls != nullptr && !fn_at_.contains(*va)) {   // a function of the C++ library the compiler's code identified: written as the library's own
        if (const auto known = in_.names->find(*va); known != in_.names->end() && known->second.starts_with("_")) {
            std::string id = known->second;
            if (const std::size_t cut = id.rfind('_'); cut != std::string::npos && id.size() - cut > 5 && id.find_first_not_of("0123456789ABCDEF", cut + 1) == std::string::npos)
                id.resize(cut);   // (two functions of one name: the engine adds the address)
            auto how = std_by_id_.end();
            for (std::size_t k = 0; k < call->args.size() && how == std_by_id_.end(); ++k)
                if (is_constant(call->args[k]) || (ir::get<ir::Name>(strip(call->args[k])) != nullptr && ir::get<ir::Name>(strip(call->args[k]))->sym && c.once_constant.contains(ir::get<ir::Name>(strip(call->args[k]))->sym->name))) how = std_by_id_.find(id + "|" + std::to_string(k));   // (a form for the argument that is a constant: the address of a string of the program, as against an object)
            if (how == std_by_id_.end()) how = std_by_id_.find(id);
            if (how != std_by_id_.end()) {
                ir::Call lib;
                lib.sym = ir::make_sym(ir::SymKind::Function, how->second, std::nullopt, true);
                lib.sym->flags.push_back("cpp-template");
                lib.args = call->args;
                ++stats_.std_calls;
                return mk_.make(std::move(lib), n->type);
            }
            if (c.fn != nullptr) unwritten_from_.insert(c.fn->name);
            if (env::get("CB_CPP_L2_TRACE").value_or("") == "6") std::fprintf(stderr, "cpp_l2: no way to write %s (%zu arguments) from %s\n", known->second.c_str(), call->args.size(), c.fn != nullptr ? c.fn->name.c_str() : "?");
        }
    }
    if (name == "__security_check_cookie") return mk_.empty();
    if (va && name != nm->sym->name && !fn_at_.contains(*va)) {   // (a library function the module names)
        ir::SymP renamed = ir::make_sym(ir::SymKind::Function, name, std::nullopt, true);
        call->target = mk_.name(renamed, call->target->type);
    }
    if (va && pointer_ == 4) {   // (a 32-bit program: pushes the call was given beyond the function's parameters are the next call's, kept in locals at the time of this one)
        const auto it = fn_at_.find(*va);
        const auto* decl = it != fn_at_.end() && fns_[it->second].role == Role::Free && !fns_[it->second].printf && fns_[it->second].thunk_to.empty() ? ir::get<ir::MethodDecl>(fns_[it->second].tree) : nullptr;
        // (the C library's functions of a fixed number of parameters, as the program calls them)
        static const std::map<std::string, std::size_t> library_arity = {
            {"memset", 3}, {"memcpy", 3}, {"memmove", 3}, {"memcmp", 3}, {"pow", 2}, {"abs", 1}, {"labs", 1}, {"fabs", 1}, {"sqrt", 1},
            {"sin", 1}, {"cos", 1}, {"tan", 1}, {"atan2", 2}, {"atan", 1}, {"floor", 1}, {"ceil", 1}, {"fmod", 2}, {"strlen", 1},
            {"strcmp", 2}, {"strcpy", 2}, {"strcat", 2}, {"strncpy", 3}, {"strncmp", 3}, {"malloc", 1}, {"free", 1}, {"tolower", 1}, {"toupper", 1}};
        std::size_t params = decl != nullptr ? decl->params.size() : 0;
        if (decl == nullptr)
            if (const auto la = library_arity.find(name); la != library_arity.end()) params = la->second;
        if ((decl != nullptr || library_arity.contains(name)) && call->args.size() > params && !(decl != nullptr && fns_[it->second].open_list)) {
            std::vector<std::pair<ir::SymP, Node*>> surplus;
            for (std::size_t i = params; i < call->args.size(); ++i) {
                ir::SymP tmp = ir::make_sym(ir::SymKind::Local, std::format("pushed_{}", c.temps.size()), std::nullopt, false, type_hint(call->args[i]));
                c.temps.push_back(tmp);
                surplus.emplace_back(tmp, call->args[i]);
            }
            call->args.resize(params);
            c.surplus_of[n] = std::move(surplus);
        }
    }
    if (va) {
        const auto it = fn_at_.find(*va);
        if (it != fn_at_.end() && fns_[it->second].printf) {
            for (Node*& a : call->args)
                if (const auto* cs = ir::get<ir::Cast>(a); cs != nullptr && ir::is<ir::Lit>(cs->x)) a = cs->x;   // (a format is the string)
            for (Node* carried : c.carried) call->args.push_back(carried);
            c.carried.clear();
            return rename("printf");
        }
    }
    // the program's own function that is a member
    if (va) {
        const auto it = fn_at_.find(*va);
        if (it != fn_at_.end()) {
            Fn& target = fns_[it->second];
            const auto own_object = [&](const Node* object, std::size_t cls) {   // (the function's own object, and one of that class: it needs no word)
                if (!ir::is<ir::This>(object) || c.cls == nullptr) return false;
                for (std::optional<std::size_t> k = static_cast<std::size_t>(c.cls - classes_.data()); k; k = classes_[*k].base)
                    if (*k == cls) return true;
                return false;
            };
            if (target.role == Role::Ctor || target.role == Role::Init) {
                if (call->args.empty() && c.this_sym != nullptr) call->args.push_back(make_this(class_ptr(static_cast<std::size_t>(c.cls - classes_.data()))));   // (the object is still in its register)
                if (call->args.empty()) return nullptr;
                const std::string cpp = classes_[target.cls].cpp;
                const TypeP ct = class_ptr(target.cls);
                std::vector<Node*> rest(call->args.begin() + 1, call->args.end());
                Node* self = call->args[0];
                if (target.idiomatic) {
                    ir::New nw;
                    nw.sym = ir::make_sym(ir::SymKind::Ctor, classes_[target.cls].leaf, cpp, false);
                    if (const auto* own = ir::get<ir::MethodDecl>(target.tree); target.told_apart && own != nullptr)   // (which of the two is called: by the types)
                        for (std::size_t k = 0, object = own->params.size() > rest.size() ? 1 : 0; k < rest.size() && k + object < own->params.size(); ++k)   // (its object is no parameter once it is written)
                            if (const auto* p = ir::get<ir::Param>(own->params[k + object]); p != nullptr && p->type) rest[k] = mk_.cast(rest[k], p->type);
                    nw.args = rest;
                    nw.outer = mk_.cast(self, ir::pointer_to(ir::void_type()));
                    Node* made = mk_.make(std::move(nw), ct);
                    return n->type && !ptr_of(n->type) && !std::holds_alternative<ir::ArrayType>(n->type->body) ? mk_.cast(made, n->type) : made;
                }
                Node* made = self;
                if (!own_object(self, target.cls)) {
                    ir::New nw;
                    nw.sym = ir::make_sym(ir::SymKind::Ctor, classes_[target.cls].leaf, cpp, false);
                    nw.outer = mk_.cast(self, ir::pointer_to(ir::void_type()));
                    made = mk_.make(std::move(nw), ct);
                }
                ir::Call m;
                m.target = made;
                m.sym = ir::make_sym(ir::SymKind::Method, target.member, cpp, false);
                m.args = rest;
                Node* made_call = mk_.make(std::move(m), ct);
                return n->type && !ptr_of(n->type) ? mk_.cast(made_call, n->type) : made_call;
            }
            if (target.role == Role::Dtor && c.fn != nullptr && c.fn->role == Role::Dtor && !call->args.empty() && [&] {
                    const Node* a = strip(call->args[0]);
                    while (const auto* cs = ir::get<ir::Cast>(a)) a = strip(cs->x);
                    return ir::is<ir::This>(a);
                }())
                return mk_.empty();   // (a destructor runs its bases' by itself)
            if (target.role == Role::Method && call->args.empty() && c.this_sym != nullptr)   // (the object is still in its register)
                call->args.push_back(make_this(class_ptr(static_cast<std::size_t>(c.cls - classes_.data()))));
            if (target.role == Role::Virtual || target.role == Role::Dtor || target.role == Role::Method) {
                if (call->args.empty()) return nullptr;
                ir::Call m;
                m.target = own_object(call->args[0], target.cls) ? call->args[0] : mk_.cast(call->args[0], class_ptr(target.cls));
                m.sym = ir::make_sym(ir::SymKind::Method, target.member, classes_[target.cls].cpp, false);
                m.args.assign(call->args.begin() + 1, call->args.end());
                m.form = ir::CallForm::Direct;
                return mk_.make(std::move(m), n->type);
            }
        }
    }
    (void)c;
    return nullptr;
}

Node* Recoverer::post(Node* n, Ctx& c) {
    if (n == nullptr) return nullptr;
    if (Node* loop = array_loop(n)) return loop;
    if (ir::is<ir::Name>(n) || ir::is<ir::Lit>(n))
        if (Node* g = string_or_global(n)) return g;
    if (c.this_sym != nullptr) {
        if (const auto* nm = ir::get<ir::Name>(n); nm != nullptr && nm->sym && (nm->sym->name == c.this_sym->name || c.aliases.contains(nm->sym->name)) && c.cls != nullptr)
            return make_this(class_ptr(static_cast<std::size_t>(c.cls - classes_.data())));
    }
    if (auto* a = ir::get<ir::Assign>(n); a != nullptr && !a->op && is_float(type_hint(a->target)))
        if (const auto* l = ir::get<ir::Lit>(strip(a->value)); l != nullptr && std::holds_alternative<std::string>(l->value)) {
            // a string's address kept in a float's slot (the CRT's pow hands "-NAN" on in its result's place): stored as the pointer it is
            const TypeP cp = ir::pointer_to(ir::class_type("char"));
            a->target = mk_.unary("*", mk_.cast(mk_.unary("&", a->target, ir::pointer_to(type_hint(a->target))), ir::pointer_to(cp)), cp);
            a->value = strip(a->value);
            return n;
        }
    if ((ir::is<ir::ExprStmt>(n) || ir::is<ir::Return>(n) || ir::is<ir::If>(n) || ir::is<ir::Switch>(n)) && !c.surplus_of.empty()) {
        std::vector<Node*> stmts;
        for (Node* k : ir::walk(n))
            if (const auto it = c.surplus_of.find(k); it != c.surplus_of.end()) {
                for (auto& [sym, value] : it->second) {
                    ir::Assign as;
                    as.target = mk_.name(sym, sym->type);
                    as.value = value;
                    stmts.push_back(mk_.make(ir::ExprStmt{mk_.make(std::move(as))}));
                    c.carried.push_back(mk_.name(sym, sym->type));
                }
                c.surplus_of.erase(it);
            }
        if (!stmts.empty()) {
            stmts.push_back(n);
            return mk_.make(ir::Block{stmts});
        }
    }
    if (const auto* e = ir::get<ir::ExprStmt>(n)) {
        // `p = swi(n); (*p)();`: the program stops (a failed check): std::abort
        const Node* x = strip(e->expr);
        if (const auto* a = ir::get<ir::Assign>(x); a != nullptr && !a->op)
            if (const auto* t = ir::get<ir::Name>(strip(a->target)); t != nullptr && t->sym && c.traps.contains(t->sym->name)) {
                ir::Call ab;
                ab.sym = ir::make_sym(ir::SymKind::Function, "std::abort", std::nullopt, true);
                return mk_.make(ir::ExprStmt{mk_.make(std::move(ab), ir::void_type())});
            }
        const Node* callish = x;
        if (const auto* a2 = ir::get<ir::Assign>(x); a2 != nullptr && !a2->op) callish = strip(a2->value);
        if (const auto* cl = ir::get<ir::Call>(callish); cl != nullptr && cl->target != nullptr)
            if (const auto* d = ir::get<ir::Unary>(strip(cl->target)); d != nullptr && d->op == "*")
                if (const auto* t = ir::get<ir::Name>(strip(d->x)); t != nullptr && t->sym && c.traps.contains(t->sym->name)) return mk_.make(ir::ExprStmt{mk_.empty()});
    }
    if (const auto* a = ir::get<ir::Assign>(n); a != nullptr && !a->op)   // (the result of operator delete is nothing to keep)
        if (const auto* cl = ir::get<ir::Call>(a->value); cl != nullptr && cl->sym && cl->sym->name == "operator delete") return a->value;
    if (const auto* a = ir::get<ir::Assign>(n); a != nullptr && !a->op && ir::is<ir::Empty>(a->value)) {
        if (const auto* t = ir::get<ir::Name>(strip(a->target)); t != nullptr && t->sym) c.dropped.insert(t->sym->name);
        return a->value;
    }
    if (const auto* r = ir::get<ir::Return>(n); r != nullptr && r->expr != nullptr)   // (what was the check's result is not the function's)
        if (const auto* t = ir::get<ir::Name>(strip(r->expr)); t != nullptr && t->sym && c.dropped.contains(t->sym->name)) return mk_.make(ir::Return{mk_.lit(0, ir::i32_type())});
    if (const auto* a = ir::get<ir::Assign>(n); a != nullptr && !a->op)   // (a destructor gives nothing back: what a 32-bit function leaves in a register is not a result)
        if (const auto* cl = ir::get<ir::Call>(a->value); cl != nullptr && cl->sym && cl->sym->name.starts_with("~")) return a->value;
    if (const auto* a = ir::get<ir::Assign>(n); a != nullptr && !a->op)   // `p = new C` / `p = dynamic_cast<C *>(...)`: p holds a C
        if (const auto* t = ir::get<ir::Name>(strip(a->target)); t != nullptr && t->sym) {
            const Node* v = strip(a->value);
            for (const auto* cs = ir::get<ir::Cast>(v); cs != nullptr && !(cs->conv && *cs->conv == ir::ConvKind::TryCast); cs = ir::get<ir::Cast>(v)) v = strip(cs->x);
            if (v != nullptr && (ir::is<ir::New>(v) || (ir::is<ir::Cast>(v) && ir::get<ir::Cast>(v)->conv))) {
                if (const auto k = class_of_pointer(v->type)) c.local_class[t->sym->name] = *k;
            }
        }
    if (ir::is<ir::Call>(n)) return recognise_call(n, c);
    return nullptr;
}

// A member of the object, now one of bytes, where `op` is not the same for them as for what the program has there: a number with a sign that is compared, divided or
// shifted to the right (WB32's 419b50, `0 < f_80` by jle), a pointer a number is added to (CMapPtrToPtr's table, by elements). A variable of the program is
// declared as bytes too (leaving.cpp's `level < 2`, with level -3: cmp [404000], 2 / jge).
Node* Recoverer::as_taken(Node* x, const TypeP& was, std::string_view op) const {
    const auto* member = ir::get<ir::Select>(strip(x));
    const auto* name = ir::get<ir::Name>(strip(x));
    const bool variable = name != nullptr && name->sym && name->sym->kind == ir::SymKind::Global && global_syms_.contains(name->sym->name);
    if (!variable && (member == nullptr || member->obj == nullptr || !ir::is<ir::This>(strip(member->obj)))) return x;
    if (!was || !x->type || ptr_of(x->type) != nullptr || scalar_bytes(x->type) != (ptr_of(was) != nullptr ? pointer_ : scalar_bytes(was))) return x;
    if (op == "<" || op == "<=" || op == ">" || op == ">=" || op == "/" || op == "%" || op == ">>") {
        const auto* of = std::get_if<ir::ClassType>(&was->body);
        const auto* prim = std::get_if<ir::PrimType>(&was->body);
        const bool sign = (of != nullptr && (of->name == "int4" || of->name == "int8")) || (prim != nullptr && (prim->prim == ir::Prim::I32 || prim->prim == ir::Prim::I64));
        return sign ? mk_.cast(x, was) : x;
    }
    if (op != "+" && op != "-") return x;
    const auto* pointer = ptr_of(was);
    if (pointer == nullptr || !pointer->to || std::holds_alternative<ir::VoidType>(pointer->to->body) || scalar_bytes(pointer->to) == 1) return x;
    return mk_.cast(x, was);
}

void Recoverer::rewrite(Node*& n, Ctx& c) {
    if (n == nullptr) return;
    if (c.this_sym != nullptr && (ir::is<ir::Select>(n) || ir::is<ir::Unary>(n) || ir::is<ir::Index>(n)))
        if (Node* a = this_access(n, c)) {   // (a member of the object, before its parts are rewritten)
            n = a;
            return;
        }
    if (c.this_sym != nullptr && c.cls != nullptr)
        if (const auto* b = ir::get<ir::Binary>(n); b != nullptr && b->op == "+" && is_name(b->left, c.this_sym->name))
            if (const auto* nm = ir::get<ir::Name>(strip(b->left)); nm != nullptr && nm->sym)
                if (const auto* pt = ptr_of(c.this_type ? c.this_type : nm->sym->type); pt != nullptr && scalar_bytes(pt->to) > 1)
                    if (const auto k = int_of(b->right))
                        for (const auto& [base, mdisp] : c.cls->secondary)
                            if (*k * scalar_bytes(pt->to) == mdisp) {   // the address of a base's sub-object
                                const auto me = static_cast<std::size_t>(c.cls - classes_.data());
                                n = base_cast(make_this(class_ptr(me)), me, base, mdisp);
                                return;
                            }
    if (c.this_sym != nullptr && c.cls != nullptr)
        if (const auto* u = ir::get<ir::Unary>(n); u != nullptr && u->op == "&" && !u->postfix)
            if (const auto r = this_offset(u->x, c))
                for (const auto& [b, mdisp] : c.cls->secondary)
                    if (r->first == mdisp) {   // the address of a base's sub-object
                        const auto me = static_cast<std::size_t>(c.cls - classes_.data());
                        n = base_cast(mk_.this_node(class_ptr(me)), me, b, mdisp);
                        return;
                    }
    if (Node* p = pre(n, c)) n = p;
    const auto* sum = ir::get<ir::Binary>(n);
    const TypeP left = sum != nullptr && sum->left != nullptr ? strip(sum->left)->type : TypeP(), right = sum != nullptr && sum->right != nullptr ? strip(sum->right)->type : TypeP();
    ir::visit(*n, [&](auto& k) { k.each_child([&](Node*& child) { rewrite(child, c); }); });
    if (auto* b = ir::get<ir::Binary>(n); b != nullptr && b == sum) {   // (a member is declared as the bytes it has: what the program takes it for here is said here)
        if (b->left != nullptr) b->left = as_taken(b->left, left, b->op);
        if (b->right != nullptr) b->right = as_taken(b->right, right, b->op);
    }
    if (Node* r = post(n, c)) n = r;
}

// ---------------------------------------------------------------------------------------------------------------- building

namespace {

// The statements of a body as a mutable list.
std::vector<Node*>& body_list(ir::MethodDecl& m) {
    if (auto* one = std::get_if<Node*>(&m.body)) {
        std::vector<Node*> v;
        if (*one != nullptr) v.push_back(*one);
        m.body = std::move(v);
    }
    return std::get<std::vector<Node*>>(m.body);
}

}  // namespace

// The decompiler names a frame variable by its offset (`auStack_50` is at -0x50) and gives an array and the variable after it two names:
// `auStack_38` is where the array of three words at -0x50 ends. The one object is the array and a pointer past its end.
void Recoverer::merge_frame_arrays(Node* tree) {
    struct Var {
        Node* decl;
        std::int64_t at;
        TypeP type;
    };
    std::map<std::string, Var> vars;
    auto offset_of = [](const std::string& n) -> std::optional<std::int64_t> {
        const std::size_t k = n.rfind("Stack_");
        if (k == std::string::npos) return std::nullopt;
        return text::parse_int<std::int64_t>(n.substr(k + 6), 16);
    };
    for (Node* n : ir::walk(tree))
        if (const auto* l = ir::get<ir::Local>(n); l != nullptr && l->sym)
            if (const auto at = offset_of(l->sym->name)) vars[l->sym->name] = {n, *at, l->type};
    struct Past {
        ir::SymP array;
        std::int64_t count;
        TypeP type;
    };
    std::map<std::string, Past> past;   // the variable that is an array's end
    // Arrays that follow one another in the frame (the second begins where the first ends) are one region of the first's: the later ones are named
    // as a place in it, and it is declared as long as the whole run.
    std::map<std::int64_t, std::string> array_at;
    for (auto& [name, v] : vars)
        if (v.type && std::holds_alternative<ir::ArrayType>(v.type->body) && std::get<ir::ArrayType>(v.type->body).count) array_at[v.at] = name;
    const auto bytes_of = [&](const Var& v) {
        const auto& a = std::get<ir::ArrayType>(v.type->body);
        return static_cast<std::int64_t>(*a.count) * scalar_bytes(a.elem);
    };
    std::set<std::string> later;
    std::map<std::string, std::string> next_of;
    for (auto& [name, v] : vars) {
        if (!array_at.contains(v.at) || array_at.at(v.at) != name || scalar_bytes(std::get<ir::ArrayType>(v.type->body).elem) == 0) continue;
        if (const auto it = array_at.find(v.at - bytes_of(v)); it != array_at.end() && it->second != name) {
            next_of[name] = it->second;
            later.insert(it->second);
        }
    }
    for (auto& [name, v] : vars) {
        if (!next_of.contains(name) || later.contains(name)) continue;   // (the first of a run)
        const std::int64_t unit = scalar_bytes(std::get<ir::ArrayType>(v.type->body).elem);
        std::int64_t elems = static_cast<std::int64_t>(*std::get<ir::ArrayType>(v.type->body).count);
        std::vector<std::string> run;
        for (std::string at = name; next_of.contains(at);) {
            at = next_of.at(at);
            const Var& w = vars.at(at);
            if (scalar_bytes(std::get<ir::ArrayType>(w.type->body).elem) != unit) break;
            run.push_back(at);
            past[at] = Past();
            past[at].count = elems;
            elems += static_cast<std::int64_t>(*std::get<ir::ArrayType>(w.type->body).count);
        }
        if (run.empty()) continue;
        // (bytes put together are the frame's room, not a processor register's, which 16 or 32 unknown bytes would be taken for)
        TypeP whole = ir::array_of(unit == 1 ? ir::class_type("uint1") : std::get<ir::ArrayType>(v.type->body).elem);
        std::get<ir::ArrayType>(const_cast<ir::Type&>(*whole).body).count = static_cast<std::uint64_t>(elems);
        ir::get<ir::Local>(v.decl)->type = whole;
        for (const std::string& r : run) past[r].array = ir::get<ir::Local>(v.decl)->sym, past[r].type = whole;
    }
    if (past.empty()) return;
    for (Node* n : ir::walk(tree)) {
        ir::visit(*n, [&](auto& k) {
            k.each_child([&](Node*& child) {
                const auto* nm = ir::get<ir::Name>(child);
                if (nm == nullptr || !nm->sym) return;
                const auto it = past.find(nm->sym->name);
                if (it == past.end()) return;
                const Past& p = it->second;
                const TypeP elem_ptr = ir::pointer_to(std::get<ir::ArrayType>(p.type->body).elem);
                child = mk_.binary("+", mk_.name(p.array, p.type), mk_.lit(p.count), elem_ptr);
            });
        });
    }
    for (Node* n : ir::walk(tree))
        if (const auto* l = ir::get<ir::Local>(n); l != nullptr && l->sym && past.contains(l->sym->name)) n->kind = ir::Kind(std::in_place_type<ir::Empty>);
}

// A 32-bit function that has exception handling registers a record on the thread's chain (`*unaff_FS_OFFSET = record`) and keeps its
// state in the record's words: what the unwinder reads, not what the source says. Removed here (the compiler makes them).
void Recoverer::strip_seh(Node* tree, Fn* fn) {
    std::set<std::string> records, single;   // (`single`: the engine shows the record's words as variables of their own, and registers the first one's address)
    for (Node* n : ir::walk(tree)) {
        const auto* e = ir::get<ir::ExprStmt>(n);
        const auto* a = e != nullptr ? ir::get<ir::Assign>(e->expr) : nullptr;
        if (a == nullptr || a->op) continue;
        const auto* t = ir::get<ir::Unary>(strip(a->target));
        const auto* tn = t != nullptr && t->op == "*" ? ir::get<ir::Name>(strip(t->x)) : nullptr;
        if (tn == nullptr || !tn->sym || !tn->sym->name.starts_with("unaff_FS_OFFSET")) continue;
        const Node* v = strip(a->value);
        while (const auto* cs = ir::get<ir::Cast>(v)) v = strip(cs->x);
        if (const auto* vn = ir::get<ir::Name>(v); vn != nullptr && vn->sym) records.insert(vn->sym->name);
        const auto* place = ir::get<ir::Unary>(v);
        const auto* of = place != nullptr && place->op == "&" && !place->postfix ? ir::get<ir::Name>(strip(place->x)) : nullptr;
        const auto* named = ir::get<ir::AddressOf>(v);
        const ir::SymP word = of != nullptr ? of->sym : named != nullptr ? named->sym : nullptr;
        if (word && word->name.find("Stack_") != std::string::npos) records.insert(word->name), single.insert(word->name);
    }
    if (records.empty()) return;
    // The record's third word is the state. Where the engine shows the record as an array of two words, the state is the variable after it (at the
    // frame offset the record's words would continue to): the same word, named apart.
    std::set<std::string> state_vars, handler_vars, stack_vars;   // (`stack_vars`: the word before the record, where a function with a catch keeps ESP for the one that catches)
    {
        std::map<std::int64_t, std::string> by_offset;
        std::map<std::string, std::int64_t> record_at;
        std::vector<std::int64_t> single_at;
        for (Node* n : ir::walk(tree))
            if (const auto* l = ir::get<ir::Local>(n); l != nullptr && l->sym)
                if (const std::size_t k = l->sym->name.rfind("Stack_"); k != std::string::npos)
                    if (const auto at = text::parse_int<std::int64_t>(l->sym->name.substr(k + 6), 16)) {
                        by_offset[*at] = l->sym->name;
                        if (single.contains(l->sym->name)) single_at.push_back(*at);
                        if (records.contains(l->sym->name) && l->type)
                            if (const auto* a = std::get_if<ir::ArrayType>(&l->type->body); a != nullptr && a->count && *a->count == 2) record_at[l->sym->name] = *at;
                    }
        for (const auto& [name, at] : record_at)
            if (const auto it = by_offset.find(at - 8); it != by_offset.end()) state_vars.insert(it->second);
        for (const auto& [at, name] : by_offset)
            if (const auto it = by_offset.find(at + 4); records.contains(name) && it != by_offset.end()) stack_vars.insert(it->second);
        for (const std::int64_t at : single_at) {
            if (const auto it = by_offset.find(at - 8); it != by_offset.end()) state_vars.insert(it->second);
            if (const auto it = by_offset.find(at - 4); it != by_offset.end()) handler_vars.insert(it->second);
        }
    }
    // the stub is `mov eax, FuncInfo` and a jump (after, in a function with a stack cookie, a few instructions that check it)
    const auto note_stub = [&](std::int64_t value) {
        if (in_.image == nullptr || static_cast<std::uint64_t>(value) < base_) return;
        const auto stub = in_.image->read_rva(static_cast<std::uint64_t>(value) - base_, 64);
        if (!stub) return;
        for (std::size_t k = 0; k + 6 <= stub->size(); ++k)
            if ((*stub)[k] == 0xB8 && (*stub)[k + 5] == 0xE9) {
                fn->eh_info = static_cast<std::uint32_t>((*stub)[k + 1] | ((*stub)[k + 2] << 8) | ((*stub)[k + 3] << 16)) | (static_cast<std::uint32_t>((*stub)[k + 4]) << 24);
                break;
            }
    };
    // (the state a store gives: a number, or a word whose low byte is one -- `CONCAT31(what was there, 2)`, `(what was there) << 8`)
    const auto state_given = [&](const Node* v) -> std::optional<std::int64_t> {
        if (const auto whole = int_of(v)) return whole;
        const Node* x = strip(v);
        while (const auto* cs = ir::get<ir::Cast>(x)) x = strip(cs->x);
        if (const auto* c = ir::get<ir::Call>(x); c != nullptr && c->args.size() == 2)
            if (const auto* nm = ir::get<ir::Name>(strip(c->target)); nm != nullptr && nm->sym && nm->sym->name == "CONCAT31") return int_of(c->args[1]);
        if (const auto* b = ir::get<ir::Binary>(x); b != nullptr && b->op == "<<" && int_of(b->right) == 8) return 0;
        return std::nullopt;
    };
    // the frame record's words: [1] the address of the handler's stub (which names the FuncInfo), [2] the state; what is in each statement's state
    if (fn != nullptr) {
        std::int32_t state = -1;
        for (Node* n : ir::walk(tree)) {
            fn->states[n] = state;
            const auto* a = ir::get<ir::Assign>(n);
            if (a == nullptr || a->op) continue;
            if (!state_vars.empty() || !handler_vars.empty()) {   // (a store to the state variable: of a number, the state; a byte of it, the state's low byte)
                const Node* t = strip(a->target);
                if (const auto* sel = ir::get<ir::Select>(t)) t = strip(sel->obj);
                if (const auto* tn = ir::get<ir::Name>(t); tn != nullptr && tn->sym && state_vars.contains(tn->sym->name))
                    if (const auto value = state_given(a->value)) state = static_cast<std::int32_t>(*value);
                if (const auto* tn = ir::get<ir::Name>(t); tn != nullptr && tn->sym && handler_vars.contains(tn->sym->name))
                    if (const auto value = int_of(a->value)) note_stub(*value);
            }
            const auto* ix = ir::get<ir::Index>(strip(a->target));
            const auto* rn = ix != nullptr ? ir::get<ir::Name>(strip(ix->arr)) : nullptr;
            if (rn == nullptr || !rn->sym || !records.contains(rn->sym->name)) continue;
            const std::vector<Node*> idx = ir::statements(ix->index);
            const auto word = idx.size() == 1 ? int_of(idx[0]) : std::nullopt;
            const auto value = int_of(a->value);
            if (!word || !value) continue;
            if (env::get("CB_CPP_L2_TRACE").value_or("") == "5") std::fprintf(stderr, "cpp_l2: %s frame record word %lld = %llx\n", fn->name.c_str(), static_cast<long long>(*word), static_cast<unsigned long long>(*value));
            if (*word == 2) {
                state = static_cast<std::int32_t>(*value);
            } else if (*word == 1) {
                note_stub(*value);
            }
        }
    }
    // `mov eax, [ebp - 0Ch] / mov fs:[0], eax / ret`: EAX only carried the record's first word, the chain, back; read as a result it is a word of the record
    // nothing sets once its stores are gone. No caller can use it: 0 is said for it (not `void`: a method's type is its base class's too).
    for (Node* n : ir::walk(tree)) {
        auto* r = ir::get<ir::Return>(n);
        const Node* given = r != nullptr ? strip(r->expr) : nullptr;
        while (given != nullptr && ir::is<ir::Cast>(given)) given = strip(ir::get<ir::Cast>(given)->x);
        const auto* ix = given != nullptr ? ir::get<ir::Index>(given) : nullptr;
        const auto* of = ix != nullptr ? ir::get<ir::Name>(strip(ix->arr)) : nullptr;
        if (const auto* word = given != nullptr ? ir::get<ir::Name>(given) : nullptr; word != nullptr && word->sym && single.contains(word->sym->name)) r->expr = mk_.lit(0);
        if (of == nullptr || !of->sym || !records.contains(of->sym->name)) continue;
        const std::vector<Node*> idx = ir::statements(ix->index);
        if (const auto word = idx.size() == 1 ? int_of(idx[0]) : std::nullopt; word && *word == 0) r->expr = mk_.lit(0);
    }
    auto touches = [&](const Node* x) {
        for (const Node* k : ir::walk(const_cast<Node*>(x))) {
            const auto* nm = ir::get<ir::Name>(k);
            if (nm != nullptr && nm->sym && (nm->sym->name.starts_with("unaff_FS_OFFSET") || records.contains(nm->sym->name) || state_vars.contains(nm->sym->name) || handler_vars.contains(nm->sym->name))) return true;
        }
        return false;
    };
    for (Node* n : ir::walk(tree)) {
        const auto* e = ir::get<ir::ExprStmt>(n);
        if (e == nullptr) continue;
        const auto* a = ir::get<ir::Assign>(e->expr);
        if (a != nullptr && !a->op && (touches(a->target) || touches(a->value))) n->kind = ir::Kind(std::in_place_type<ir::ExprStmt>, ir::ExprStmt{mk_.empty()});
    }
    // (the word that keeps ESP: given an address in the frame and read by nobody here; a variable of the program that lies there is read, or given something else)
    std::set<std::string> arrays;
    for (const Node* n : ir::walk(tree))
        if (const auto* l = ir::get<ir::Local>(n); l != nullptr && l->sym && l->type && std::holds_alternative<ir::ArrayType>(l->type->body)) arrays.insert(l->sym->name);
    for (const std::string& name : stack_vars) {
        std::size_t said = 0;
        std::vector<Node*> given;
        for (Node* n : ir::walk(tree)) {
            if (const auto* nm = ir::get<ir::Name>(n); nm != nullptr && nm->sym && nm->sym->name == name) ++said;
            if (const auto* at = ir::get<ir::AddressOf>(n); at != nullptr && at->sym && at->sym->name == name) ++said;
            const auto* e = ir::get<ir::ExprStmt>(n);
            const auto* a = e != nullptr && e->expr != nullptr ? ir::get<ir::Assign>(strip(e->expr)) : nullptr;
            if (a == nullptr || a->op || !is_name(strip(a->target), name)) continue;
            const Node* v = strip(a->value);
            while (const auto* cs = ir::get<ir::Cast>(v)) v = strip(cs->x);
            if (const auto* sum = ir::get<ir::Binary>(v); sum != nullptr && (sum->op == "+" || sum->op == "-") && int_of(sum->right)) v = strip(sum->left);
            while (const auto* cs = ir::get<ir::Cast>(v)) v = strip(cs->x);
            const auto* of = ir::get<ir::Unary>(v);
            const auto* nm = ir::get<ir::Name>(of != nullptr && of->op == "&" ? strip(of->x) : v);
            const auto* at = ir::get<ir::AddressOf>(v);
            const ir::SymP place = nm != nullptr ? nm->sym : at != nullptr ? at->sym : nullptr;
            const bool array = place && arrays.contains(place->name);
            if (place && (place->name.find("Stack_") != std::string::npos || place->name.starts_with("stack0x")) && (array || at != nullptr || of != nullptr)) given.push_back(n);
        }
        if (given.empty() || given.size() != said) continue;
        for (Node* n : given) n->kind = ir::Kind(std::in_place_type<ir::ExprStmt>, ir::ExprStmt{mk_.empty()});
        state_vars.insert(name);   // (its declaration goes with the record's)
    }
    // (and their declarations, where nothing says them any more)
    std::set<std::string> used;
    for (Node* n : ir::walk(tree)) {
        if (const auto* nm = ir::get<ir::Name>(n); nm != nullptr && nm->sym) used.insert(nm->sym->name);
        if (const auto* at = ir::get<ir::AddressOf>(n); at != nullptr && at->sym) used.insert(at->sym->name);
    }
    if (auto* method = ir::get<ir::MethodDecl>(tree))
        std::erase_if(body_list(*method), [&](const Node* n) {
            const auto* l = ir::get<ir::Local>(n);
            return l != nullptr && l->sym && l->init == nullptr && !used.contains(l->sym->name) &&
                   (l->sym->name.starts_with("unaff_FS_OFFSET") || records.contains(l->sym->name) || state_vars.contains(l->sym->name) || handler_vars.contains(l->sym->name));
        });
}

void Recoverer::note_tables(Node* tree, Ctx& ctx) {
    std::set<std::string> many, others;
    // `obj->f_0`, the first word of an object a variable points to: the variable
    const auto first_word_of = [&](const Node* x) -> Node* {
        const auto* sel = ir::get<ir::Select>(x);
        if (pointer_ != 4 || sel == nullptr || !sel->sym || sel->sym->name != "f_0") return nullptr;
        const Node* o = strip(sel->obj);
        if (const auto* du = ir::get<ir::Unary>(o); du != nullptr && du->op == "*" && !du->postfix) o = strip(du->x);
        while (const auto* cs = ir::get<ir::Cast>(o)) o = strip(cs->x);
        return is_name_node(o) || ir::is<ir::This>(o) ? const_cast<Node*>(o) : nullptr;
    };
    for (Node* n : ir::walk(tree)) {
        const auto* a = ir::get<ir::Assign>(n);
        if (a == nullptr || a->op) continue;
        const auto* t = ir::get<ir::Name>(strip(a->target));
        if (t != nullptr && t->sym) {
            const Node* val = strip(a->value);
            while (const auto* cs = ir::get<ir::Cast>(val)) val = strip(cs->x);
            if (const auto* sw = ir::get<ir::Call>(val))
                if (const auto* sn = ir::get<ir::Name>(sw->target); sn != nullptr && sn->sym && sn->sym->name == "swi") ctx.traps.insert(t->sym->name);
            // `p = *(code **)(*obj + offset)`: a function of the object's table
            if (const auto* d = ir::get<ir::Unary>(val); d != nullptr && d->op == "*" && !d->postfix) {
                const Node* addr = strip(d->x);
                while (const auto* cs = ir::get<ir::Cast>(addr)) addr = strip(cs->x);
                std::int64_t off = 0;
                const Node* table = addr;
                if (const auto* b = ir::get<ir::Binary>(addr); b != nullptr && b->op == "+") {
                    if (const auto k = int_of(b->right)) {
                        off = *k;
                        table = strip(b->left);
                    }
                }
                while (const auto* cs = ir::get<ir::Cast>(table)) table = strip(cs->x);
                if (const auto* tu = ir::get<ir::Unary>(table); tu != nullptr && tu->op == "*" && !tu->postfix) {
                    Node* object = strip(tu->x);
                    while (const auto* cs = ir::get<ir::Cast>(object)) object = strip(cs->x);   // (`*(unsigned int **)a1`)
                    if (is_name_node(object) || ir::is<ir::This>(object)) ctx.slots[t->sym->name] = {object, off};
                } else if (Node* object = first_word_of(table); object != nullptr) {
                    ctx.slots[t->sym->name] = {object, off};
                }
            }
        }
        const Node* loaded = strip(a->value);
        while (const auto* cs = ir::get<ir::Cast>(loaded)) loaded = strip(cs->x);   // (`psVar1 = (T *)*obj`)
        const auto* v = ir::get<ir::Unary>(loaded);
        if (t == nullptr || !t->sym) continue;
        const bool first_word = first_word_of(loaded) != nullptr;
        if (!first_word && (v == nullptr || v->op != "*" || v->postfix)) {
            if (pointer_ == 4) others.insert(t->sym->name);
            continue;
        }
        if (const auto it = ctx.tables.find(t->sym->name); it != ctx.tables.end()) {
            const Node* const before = first_word_of(it->second);
            const Node* const now = first_word_of(loaded);
            const auto* x = ir::get<ir::Name>(before);
            const auto* y = ir::get<ir::Name>(now);
            if (x == nullptr || y == nullptr || !x->sym || !y->sym || x->sym->name != y->sym->name) many.insert(t->sym->name);   // (the same object's table loaded again is the same table)
        }
        ctx.tables[t->sym->name] = const_cast<Node*>(loaded);
    }
    for (const std::string& n : many) ctx.tables.erase(n);
    for (const std::string& n : others) ctx.tables.erase(n);   // (also used for something that is no table)
    for (const auto& [n, slot] : ctx.slots) ctx.tables.erase(n);   // (a function of a table is no table)
}


// ---------------------------------------------------------------------------------------------------------------- try and catch

// What the stack held of a function when its prolog was done: the return address is at offset 0 and the pushes and the allocation lie below
// it, so the frame the exception handling gives a funclet (the code of a catch) is that many bytes below the entry's stack pointer, and
// the variable the decompiler names `Stack_<n>` is at n bytes below the entry. From the function's unwind codes.
std::optional<std::int64_t> Recoverer::frame_total(Va va) const {
    if (in_.image == nullptr || va < static_cast<Va>(base_)) return std::nullopt;
    const std::uint32_t rva = static_cast<std::uint32_t>(va - static_cast<Va>(base_));
    for (const formats::pe::RuntimeFunction& rf : in_.image->runtime_functions()) {
        if (rf.begin != rva || rf.chained) continue;
        const auto head = in_.image->read_rva(rf.unwind, 4);
        if (!head || head->size() < 4) return std::nullopt;
        const std::size_t count = (*head)[2];
        const auto codes = in_.image->read_rva(rf.unwind + 4, count * 2);
        if (!codes || codes->size() < count * 2) return std::nullopt;
        std::int64_t total = 0;
        for (std::size_t at = 0; at < count;) {
            const std::uint8_t op = (*codes)[at * 2 + 1] & 0xf, info = (*codes)[at * 2 + 1] >> 4;
            switch (op) {
                case 0: total += 8; at += 1; break;   // push
                case 1:                               // a large allocation
                    if (info == 0) {
                        total += 8 * static_cast<std::int64_t>((*codes)[(at + 1) * 2] | ((*codes)[(at + 1) * 2 + 1] << 8));
                        at += 2;
                    } else {
                        total += static_cast<std::int64_t>((*codes)[(at + 1) * 2] | ((*codes)[(at + 1) * 2 + 1] << 8) | ((*codes)[(at + 2) * 2] << 16) |
                                                           (static_cast<std::int64_t>((*codes)[(at + 2) * 2 + 1]) << 24));
                        at += 3;
                    }
                    break;
                case 2: total += 8 * info + 8; at += 1; break;   // a small allocation
                case 3: at += 1; break;                          // the frame register is set
                case 4: case 8: at += 2; break;                  // a register saved (no change in the stack pointer)
                case 5: case 9: at += 3; break;
                case 10: total += info ? 48 : 40; at += 1; break;
                default: return std::nullopt;
            }
        }
        return total;
    }
    return std::nullopt;
}

// The type and size of what a throw throws, from its ThrowInfo (the first of its catchable types is the thrown type itself).
std::optional<std::pair<std::string, std::int64_t>> Recoverer::throw_info(std::uint64_t at) const {
    if (in_.image == nullptr || at < base_) return std::nullopt;
    const bool wide = pointer_ == 8;
    const auto word = [&](std::uint64_t rva) -> std::optional<std::uint32_t> {
        const auto b = in_.image->read_rva(rva, 4);
        if (!b || b->size() < 4) return std::nullopt;
        return static_cast<std::uint32_t>((*b)[0] | ((*b)[1] << 8) | ((*b)[2] << 16)) | (static_cast<std::uint32_t>((*b)[3]) << 24);
    };
    const auto to_rva = [&](std::uint32_t v) { return wide ? std::uint64_t{v} : v >= base_ ? std::uint64_t{v} - base_ : std::uint64_t{0}; };
    const std::uint64_t info = at - base_;
    const auto array = word(info + 12);
    if (!array) return std::nullopt;
    const auto first = word(to_rva(*array) + 4);
    if (!first) return std::nullopt;
    const auto type = word(to_rva(*first) + 4);
    const auto size = word(to_rva(*first) + 20);
    if (!type || !size) return std::nullopt;
    std::string decorated;
    for (std::uint64_t k = to_rva(*type) + (wide ? 16 : 8); decorated.size() < 256; ++k) {
        const auto b = in_.image->read_rva(k, 1);
        if (!b || b->empty() || (*b)[0] == 0) break;
        decorated.push_back(static_cast<char>((*b)[0]));
    }
    return std::make_pair(decorated, static_cast<std::int64_t>(*size));
}

// A caught or thrown type as C++ writes it, and the structure declared for a type of the program's own that has no class.
TypeP Recoverer::exception_type(const std::string& decorated, std::int64_t size) {
    static const std::map<std::string, const char*> builtin = {{".H", "i32"}, {".I", "u32"}, {".D", "i8"}, {".E", "u8"}, {".F", "i16"}, {".G", "u16"},
                                                                {".J", "i32"}, {".K", "u32"}, {".M", "f32"}, {".N", "f64"}, {".X", "void"}, {"._N", "bool"}};
    // a pointer to one of those (`throw "text"`: `.PAD`, or `.PBD` for `const char*`), which has no name to declare a structure by
    for (const std::string_view pointer : {".PA", ".PB", ".PEA", ".PEB"})
        if (decorated.starts_with(pointer))
            if (const std::string to = "." + decorated.substr(pointer.size()); builtin.contains(to)) return ir::pointer_to(exception_type(to, 0));
    if (const auto it = builtin.find(decorated); it != builtin.end()) {
        const std::string t = it->second;
        if (t == "i32") return ir::prim_type(ir::Prim::I32);
        if (t == "u32") return ir::prim_type(ir::Prim::U32);
        if (t == "i8") return ir::prim_type(ir::Prim::I8);
        if (t == "u8") return ir::prim_type(ir::Prim::U8);
        if (t == "i16") return ir::prim_type(ir::Prim::I16);
        if (t == "u16") return ir::prim_type(ir::Prim::U16);
        if (t == "f32") return ir::prim_type(ir::Prim::F32);
        if (t == "f64") return ir::prim_type(ir::Prim::F64);
        if (t == "bool") return ir::prim_type(ir::Prim::Bool);
        return ir::void_type();
    }
    // a pointer to a class (`.PAVCException@@`, 64-bit `.PEAV...`; `B` for `const`): what the 1990s' class library throws and catches
    for (const std::string_view pointer : {".PAV", ".PAU", ".PBV", ".PBU", ".PEAV", ".PEAU", ".PEBV", ".PEBU"})
        if (decorated.starts_with(pointer)) return ir::pointer_to(exception_type(std::string(".?A") + pointer.back() + decorated.substr(pointer.size()), 0));
    std::string name = decorated;
    if (const auto readable = symbols::demangle::type_name(decorated)) name = *readable;
    std::vector<std::string> parts;
    for (const std::string& p : name_parts(name)) parts.push_back(ident(p));
    const std::string cpp = text::join(parts, "::");
    for (const Cls& k : classes_)
        if (k.name == name) return ir::class_type(k.cpp);
    if (cpp.starts_with("std::")) return ir::class_type(cpp);   // (the library's: it declares them)
    std::int64_t& known = thrown_[cpp];
    known = std::max<std::int64_t>({known, size, 1});
    return ir::class_type(cpp);
}

// The statements of a function that lie in a try block, wrapped in it with the funclets of its handlers as its catch blocks.
bool Recoverer::wire_try_catch(Fn& f) {
    const auto fail = [&](int where) {
        if (env::get("CB_CPP_L2_TRACE").has_value()) std::fprintf(stderr, "cpp_l2: try/catch of %s not wired (%d)\n", f.name.c_str(), where);
        return false;
    };
    if (env::get("CB_CPP_L2_TRACE").value_or("") == "5" && f.eh_info != 0) std::fprintf(stderr, "cpp_l2: %s frame record names FuncInfo %llx (%zu of the program's)\n", f.name.c_str(), static_cast<unsigned long long>(f.eh_info), eh_by_info_.size());
    const symbols::cpp_eh::Function* found = nullptr;
    if (pointer_ == 8) {
        if (const auto at = eh_at_.find(f.va); at != eh_at_.end()) found = at->second;
    } else if (f.eh_info != 0) {
        if (const auto at = eh_by_info_.find(f.eh_info); at != eh_by_info_.end()) found = at->second;
    }
    if (found == nullptr) return fail(1);
    const symbols::cpp_eh::Function& eh = *found;
    const auto total = pointer_ == 8 ? frame_total(f.va) : std::optional<std::int64_t>(4);   // (a 32-bit frame register is 4 bytes below the entry)
    if (!total) return fail(2);
    auto* m = ir::get<ir::MethodDecl>(f.tree);
    // the locals of the function by the offset in their names
    std::map<std::int64_t, std::pair<ir::SymP, TypeP>> frame_locals;
    for (Node* n : ir::walk(f.tree))
        if (const auto* l = ir::get<ir::Local>(n); l != nullptr && l->sym) {
            const std::size_t k = l->sym->name.rfind("Stack_");
            if (k == std::string::npos) continue;
            if (const auto off = text::parse_int<std::int64_t>(l->sym->name.substr(k + 6), 16)) frame_locals[*off] = {l->sym, l->type ? l->type : l->sym->type};
        }
    // the state of the code at an address
    const auto state_at = [&](std::uint64_t address) -> std::optional<std::int32_t> {
        if (address < base_) return std::nullopt;
        const std::uint64_t rva = address - base_;
        std::optional<std::int32_t> state;
        for (const auto& [ip, s] : eh.ip_states) {
            if (ip > rva) break;
            state = s;
        }
        return state;
    };
    const auto first_address = [&](const Node* n) -> std::optional<std::uint64_t> {
        if (pointer_ == 4) return std::nullopt;
        if (n == nullptr || !n->origin) return std::nullopt;
        if (const auto* a = std::get_if<ir::OriginAddresses>(n->origin.get()); a != nullptr && !a->at.empty()) return a->at.front();
        return std::nullopt;
    };
    if (env::get("CB_CPP_L2_TRACE").value_or("") == "4") {
        for (const symbols::cpp_eh::TryBlock& tb : eh.tries) std::fprintf(stderr, "cpp_l2: %s try states %d..%d catch to %d\n", f.name.c_str(), tb.low, tb.high, tb.catch_high);
        for (const auto& [ip, st] : eh.ip_states) std::fprintf(stderr, "cpp_l2:   ip %llx state %d\n", static_cast<unsigned long long>(base_ + ip), st);
    }
    for (const symbols::cpp_eh::TryBlock& tb : eh.tries) {
        // the catch blocks: each handler's funclet, its uses of the frame turned into the exception and the function's own variables
        std::vector<Node*> catches;
        for (const symbols::cpp_eh::Handler& h : tb.handlers) {
            const auto fl = fn_at_.find(static_cast<Va>(pointer_ == 8 ? base_ + h.handler : h.handler));
            if (fl == fn_at_.end()) return fail(3);
            Fn& funclet = fns_[fl->second];
            if (funclet.pristine == nullptr) return fail(4);
            Node* tree = ir::clone(*in_.arena, funclet.pristine);
            auto* fm = ir::get<ir::MethodDecl>(tree);
            if (fm == nullptr || (pointer_ == 8 && fm->params.size() < 2)) return fail(5);
            // (a 64-bit funclet is given the parent's frame; a 32-bit one uses the frame register, which is the parent's)
            const ir::SymP frame = pointer_ == 8 ? ir::get<ir::Param>(fm->params[1])->sym : ir::make_sym(ir::SymKind::Local, "unaff_EBP", std::nullopt, false, ir::class_type("xunknown4"));
            const TypeP caught = h.type.empty() ? TypeP() : exception_type(h.decorated.empty() ? h.type : h.decorated, 0);
            ir::SymP var = ir::make_sym(ir::SymKind::Local, "exception", std::nullopt, false, caught);
            if (h.adjectives & 8) var->flags.push_back("ref");
            bool failed = false;
            Ctx fc;
            fc.this_sym = frame;
            fc.this_type = pointer_ == 8 ? ir::get<ir::Param>(fm->params[1])->type : TypeP();
            std::function<void(Node*&)> fold = [&](Node*& n) {
                if (n == nullptr || failed) return;
                if (ir::is<ir::Select>(n) || ir::is<ir::Unary>(n) || ir::is<ir::Index>(n)) {
                    if (const auto r = this_offset(n, fc)) {
                        const auto& [off, type] = *r;
                        const std::int64_t at_frame = pointer_ == 8 ? off : static_cast<std::int32_t>(off);   // (32-bit offsets are signed words)
                        if (at_frame == (pointer_ == 8 ? h.object : static_cast<std::int32_t>(h.object))) {   // the exception: a reference holds its address, a copy is the value
                            Node* e = mk_.name(var, caught);
                            // (a reference is the object's address: as a pointer to bytes, so that what is added to it is bytes)
                            TypeP want = n->type && ptr_of(n->type) ? n->type : ir::pointer_to(ir::class_type("uint1"));
                            n = (h.adjectives & 8) ? mk_.cast(mk_.unary("&", e, ir::pointer_to(caught)), want) : e;
                            return;
                        }
                        const auto local = frame_locals.find(pointer_ == 8 ? *total - off : *total - at_frame);
                        if (local != frame_locals.end()) {
                            n = mk_.name(local->second.first, local->second.second);
                            return;
                        }
                        failed = true;
                        return;
                    }
                }
                ir::visit(*n, [&](auto& k) { k.each_child([&](Node*& child) { fold(child); }); });
            };
            std::vector<Node*>& body = body_list(*fm);
            std::vector<Node*> kept;
            for (Node*& s : body) {
                if (ir::is<ir::Return>(s)) continue;   // (the address to go on at)
                if (const auto* l = ir::get<ir::Local>(s); l != nullptr && l->sym && l->sym->name == "unaff_EBP") continue;
                fold(s);
                kept.push_back(s);
            }
            for (Node* n : ir::walk(tree))
                if (const auto* nm = ir::get<ir::Name>(n); nm != nullptr && nm->sym && nm->sym->name == frame->name) failed = true;
            if (failed) return fail(6);
            // a variable of the handler that is only ever the caught pointer is the caught pointer: by its name, and so of its class
            if (caught && ptr_of(caught) && (h.adjectives & 8) == 0) {
                std::map<std::string, int> given;       // (how often each is assigned)
                std::set<std::string> same;
                for (const Node* st : kept)
                    for (const Node* n : ir::walk(const_cast<Node*>(st))) {
                        if (const auto* u = ir::get<ir::Unary>(n); u != nullptr && u->op == "&")
                            if (const auto* nm = ir::get<ir::Name>(strip(u->x)); nm != nullptr && nm->sym) given[nm->sym->name] += 2;   // (its place is handed on)
                        const auto* as = ir::get<ir::Assign>(n);
                        const auto* t = as != nullptr ? ir::get<ir::Name>(strip(as->target)) : nullptr;
                        if (t == nullptr || !t->sym) continue;
                        ++given[t->sym->name];
                        const Node* v = strip(as->value);
                        while (const auto* cs = ir::get<ir::Cast>(v)) v = strip(cs->x);
                        if (!as->op && t->sym->kind == ir::SymKind::Local && is_name(v, var->name)) same.insert(t->sym->name);
                    }
                std::erase_if(same, [&](const std::string& name) {   // (assigned once, and in the handler's own list: declared there, set before anything reads it)
                    return given[name] != 1 || std::ranges::none_of(kept, [&](const Node* st) {
                        const auto* l = ir::get<ir::Local>(st);
                        return l != nullptr && l->sym && l->sym->name == name;
                    });
                });
                std::erase_if(kept, [&](const Node* st) {
                    if (const auto* l = ir::get<ir::Local>(st)) return l->sym && same.contains(l->sym->name);
                    const auto* e = ir::get<ir::ExprStmt>(st);
                    const auto* as = e != nullptr ? ir::get<ir::Assign>(e->expr) : nullptr;
                    const auto* t = as != nullptr ? ir::get<ir::Name>(strip(as->target)) : nullptr;
                    return t != nullptr && t->sym && same.contains(t->sym->name);
                });
                for (Node* st : kept)
                    for (Node* n : ir::walk(st))
                        if (const auto* nm = ir::get<ir::Name>(n); nm != nullptr && nm->sym && same.contains(nm->sym->name)) {
                            n->kind = ir::Name{var};
                            n->type = caught;
                        }
            }
            ir::Catch c;
            c.sym = var;
            if (caught) c.types.push_back(caught);
            c.body = mk_.make(ir::Block{kept});
            catches.push_back(mk_.make(std::move(c)));
        }
        // the statements: runs of those in the try block's states, in every list of the function. The code after the block may keep the state
        // (the compiler only changes it where something there needs unwinding): the handlers say where the function goes on after them
        std::uint64_t limit = 0;
        for (const symbols::cpp_eh::Handler& h : tb.handlers) limit = std::max<std::uint64_t>(limit, h.continuation);
        const auto in_try = [&](std::uint64_t a, const std::optional<std::int32_t>& st) {
            if (!(st && *st >= tb.low && *st <= tb.high)) return false;
            return limit == 0 || pointer_ == 4 || a < base_ + limit;
        };
        const auto node_state = [&](const Node* n) -> std::optional<std::int32_t> {
            if (pointer_ == 4) {
                const auto it = f.states.find(n);
                if (it == f.states.end()) return std::nullopt;
                return it->second;
            }
            const auto a = first_address(n);
            return a ? state_at(*a) : std::nullopt;
        };
        const auto has_state = [&](const Node* n) { return pointer_ == 4 ? f.states.contains(n) && !ir::is<ir::Local>(n) && !ir::is<ir::Empty>(n) : first_address(n).has_value(); };
        bool wrapped = false;
        std::function<void(std::vector<Node*>&)> scan = [&](std::vector<Node*>& list) {
            std::size_t i = 0;
            while (i < list.size()) {
                const auto addr = first_address(list[i]);
                const auto state = node_state(list[i]);
                if (!(has_state(list[i]) && in_try(addr.value_or(0), state))) {
                    // (not in it: look inside)
                    Node* st = list[i];
                    if (auto* b = ir::get<ir::Block>(st)) scan(b->stmts);
                    if (auto* w = ir::get<ir::While>(st)) {
                        std::vector<Node*> inner = ir::statements(w->body);
                        scan(inner);
                        w->body = std::move(inner);
                    }
                    if (auto* d = ir::get<ir::DoWhile>(st)) {
                        std::vector<Node*> inner = ir::statements(d->body);
                        scan(inner);
                        d->body = std::move(inner);
                    }
                    if (auto* fr = ir::get<ir::For>(st)) {
                        std::vector<Node*> inner = ir::statements(fr->body);
                        scan(inner);
                        fr->body = std::move(inner);
                    }
                    if (auto* iff = ir::get<ir::If>(st))
                        for (ir::Suite* suite : {&iff->then, &iff->orelse}) {
                            std::vector<Node*> inner = ir::statements(*suite);
                            scan(inner);
                            *suite = std::move(inner);
                        }
                    ++i;
                    continue;
                }
                std::size_t end = i + 1, last = i;
                for (; end < list.size(); ++end) {
                    if (!has_state(list[end])) continue;   // (a declaration: goes with whatever it is between)
                    const auto s2 = node_state(list[end]);
                    if (!in_try(first_address(list[end]).value_or(0), s2)) break;
                    last = end;
                }
                std::vector<Node*> run(list.begin() + static_cast<std::ptrdiff_t>(i), list.begin() + static_cast<std::ptrdiff_t>(last) + 1);
                ir::Try t;
                t.body = mk_.make(ir::Block{run});
                t.catches = catches;
                list.erase(list.begin() + static_cast<std::ptrdiff_t>(i), list.begin() + static_cast<std::ptrdiff_t>(last) + 1);
                list.insert(list.begin() + static_cast<std::ptrdiff_t>(i), mk_.make(std::move(t)));
                wrapped = true;
                ++i;
            }
        };
        scan(body_list(*m));
        if (!wrapped) return fail(7);
    }
    return true;
}

// Whether an exception can come out of a call: not out of a destructor, the system's functions or what the decompiler writes as a function of its own (CONCAT31).
bool Recoverer::throws(const Node& call) {
    const auto* c = ir::get<ir::Call>(&call);
    const auto* nm = c != nullptr && c->target != nullptr ? ir::get<ir::Name>(strip(c->target)) : nullptr;
    if (nm == nullptr || !nm->sym) return true;
    if (destroying_.empty() && imports_throw_.empty() && in_.image != nullptr) {
        destroying_ = symbols::cpp_eh::x86::cleanups(*in_.image);
        for (const auto& [piece, destructor] : symbols::cpp_eh::x86::destructors(*in_.image)) destroying_.insert({piece, destructor});
        for (const formats::pe::Import& i : in_.image->imports()) {
            if (in_.import_slots == nullptr) break;
            const auto at = in_.import_slots->find(static_cast<Va>(i.slot_va));
            if (at == in_.import_slots->end()) continue;
            const std::string dll = text::upper(i.dll);   // (the class library and the C runtime throw, or call what does; a name of C++ is a library's too)
            const bool may = i.name.starts_with("?") || i.name.starts_with("#") || dll.starts_with("MFC") || dll.starts_with("MSVC");
            imports_throw_[at->second] = may && !i.name.starts_with("??1");
        }
    }
    if (const auto to = callee(c->target)) {
        if (destroying_.contains(static_cast<std::uint64_t>(*to))) return false;
        if (in_.identified == nullptr) return true;
        const auto known = in_.identified->find(*to);
        return known == in_.identified->end() || !known->second.starts_with("??1");
    }
    if (const auto it = imports_throw_.find(nm->sym->name); it != imports_throw_.end()) return it->second;
    return std::ranges::none_of(std::array<std::string_view, 4>{"CONCAT", "SUB", "ZEXT", "SEXT"}, [&](std::string_view n) { return nm->sym->name.starts_with(n); });
}

// The catches the decompiler was shown as part of their function (catch_frames.hpp), as the statement they were. Where that cannot be told from what it made
// of them, the function says so: an exception goes through it.
void Recoverer::write_catches(Fn& f) {
    if (in_.catches == nullptr) return;
    const auto shown = in_.catches->frames.find(f.va);
    if (shown == in_.catches->frames.end()) return;
    const auto marker = [&](std::uint64_t at) { return at >= static_cast<std::uint64_t>(in_.catches->memory); };
    for (Node* n : ir::walk(f.tree)) {   // (the addresses of the markers are none of the program's)
        const auto* at = n->origin ? std::get_if<ir::OriginAddresses>(n->origin.get()) : nullptr;
        if (at == nullptr || std::ranges::none_of(at->at, marker)) continue;
        ir::OriginAddresses own = *at;
        std::erase_if(own.at, marker);
        n->origin.reset();
        if (!own.at.empty()) n->origin = std::make_shared<const ir::Origin>(std::move(own));
    }
    const catches::Writing with{.arena = *in_.arena,
                                .type = [&](const symbols::cpp_eh::Handler& h) { return h.type.empty() ? TypeP() : exception_type(h.decorated.empty() ? h.type : h.decorated, 0); },
                                .throws = [&](const Node& call) { return throws(call); }};
    const std::string why = catches::write(f.tree, shown->second, with);
    if (why.empty()) return;
    ir::get<ir::MethodDecl>(f.tree)->comments.push_back("CodeBreaker: this function catches exceptions, which could not be written: " + why);
    if (env::get("CB_CPP_L2_TRACE").has_value()) std::fprintf(stderr, "cpp_l2: the catches of %s are not written: %s\n", f.name.c_str(), why.c_str());
}

Node* Recoverer::function_node(Fn& f) {
    auto* m = ir::get<ir::MethodDecl>(f.tree);
    Ctx ctx;
    ctx.fn = &f;
    strip_seh(f.tree, &f);
    f.cleans_up = f.eh_info != 0;
    write_catches(f);
    merge_frame_arrays(f.tree);
    note_tables(f.tree, ctx);
    note_passed_on(f.tree, ctx);
    if (in_.catches == nullptr || !in_.catches->frames.contains(f.va)) wire_try_catch(f);
    std::vector<Node*>& body = body_list(*m);
    for (Node* x : ir::walk(f.tree))
        if (const auto* a = ir::get<ir::Assign>(x); a != nullptr && !a->op && a->target != nullptr && a->value != nullptr)
            if (const auto* t = ir::get<ir::Name>(strip(a->target)); t != nullptr && t->sym)
                if (const auto* call = ir::get<ir::Call>(strip(a->value)); call != nullptr && call->target != nullptr)
                    if (const auto* tn = ir::get<ir::Name>(strip(call->target)); tn != nullptr && tn->sym && tn->sym->name.find("security_check_cookie") != std::string::npos) cookie_values_[f.name].insert(t->sym->name);
    {
        std::map<std::string, int> assigned;
        std::set<std::string> constant;
        for (Node* x : ir::walk(f.tree))
            if (const auto* a = ir::get<ir::Assign>(x); a != nullptr && a->target != nullptr && a->value != nullptr)
                if (const auto* t = ir::get<ir::Name>(strip(a->target)); t != nullptr && t->sym) {
                    ++assigned[t->sym->name];
                    if (!a->op && is_constant(a->value)) constant.insert(t->sym->name);
                }
        for (const std::string& name : constant)
            if (assigned[name] == 1) ctx.once_constant.insert(name);
    }
    for (Node*& s : body) rewrite(s, ctx);
    // A function that hands its result back through a place the caller gives (the first argument: a string, a structure too big for the registers)
    // returns that address too, in the result's register, which the code of the function shows no sign of: its value is the first argument.
    for (Node* n : ir::walk(f.tree)) {
        auto* a = ir::get<ir::Assign>(n);
        if (a == nullptr || a->op || a->value == nullptr) continue;
        Node* v = a->value;
        while (const auto* cs = ir::get<ir::Cast>(v)) v = cs->x;
        auto* call = ir::get<ir::Call>(v);
        if (call == nullptr || call->args.empty() || call->target == nullptr) continue;
        const auto va = callee(call->target);
        const auto it = va ? fn_at_.find(*va) : fn_at_.end();
        if (it == fn_at_.end()) continue;
        const auto* callee_decl = ir::get<ir::MethodDecl>(fns_[it->second].tree);
        if (callee_decl == nullptr || !callee_decl->ret || !std::holds_alternative<ir::VoidType>(callee_decl->ret->body)) continue;
        a->value = mk_.binary(",", v, call->args[0], call->args[0]->type);
    }
    // A function that builds an object of the C++ library in the place its first parameter gives (a string it returns) returns that address: the
    // epilogue's register held it, and the code of the function shows no more of that than a call that follows (the stack cookie's check).
    {
        std::set<std::string> places;
        const ir::Name* place = nullptr;
        for (Node* x : ir::walk(f.tree)) {
            const auto* call = ir::get<ir::Call>(x);
            if (call == nullptr || !call->sym || call->args.empty() || call->sym->name.rfind("reinterpret_cast<std::uint64_t>(new (reinterpret_cast<void*>($0))", 0) != 0) continue;
            const Node* d = strip(call->args[0]);
            while (const auto* cs = ir::get<ir::Cast>(d)) d = strip(cs->x);
            const auto* dest = ir::get<ir::Name>(d);
            if (dest != nullptr && dest->sym && dest->sym->kind == ir::SymKind::Param && places.insert(dest->sym->name).second) place = dest;
        }
        if (places.size() == 1)
            for (Node* x : ir::walk(f.tree))
                if (auto* ret = ir::get<ir::Return>(x); ret != nullptr && ret->expr != nullptr) ret->expr = mk_.name(place->sym, place->sym->type);
    }
    std::vector<Node*> kept;
    for (Node* s : body) {
        if (const auto* e = ir::get<ir::ExprStmt>(s)) {
            if (ir::is<ir::Empty>(e->expr)) continue;
            if (const auto* a = ir::get<ir::Assign>(e->expr); a != nullptr && !a->op) {
                const auto* v = ir::get<ir::Binary>(strip(a->value));
                if (v != nullptr && v->op == "^")
                    if (const auto* g = ir::get<ir::Name>(strip(v->left)); g != nullptr && g->sym && g->sym->kind == ir::SymKind::Global) continue;   // (the stack cookie)
            }
        }
        kept.push_back(s);
    }
    body = std::move(kept);
    for (const ir::SymP& t : ctx.temps) body.insert(body.begin(), mk_.make(ir::Local{t, t->type}));
    m->kind = "function";
    return f.tree;
}

// ---- what a function does to the object it is called on

// The statements of a destructor: the stores of the table pointers split it; the part before the second store is the class's own.
bool tests_delete_flag(const Node* s, const std::string& flag) {
    const auto* i = ir::get<ir::If>(s);
    if (i == nullptr) return false;
    const auto* b = ir::get<ir::Binary>(strip(i->cond));
    if (b == nullptr || b->op != "!=") return false;
    const auto* a = ir::get<ir::Binary>(strip(b->left));
    return a != nullptr && a->op == "&" && is_name(a->left, flag) && int_of(a->right) == 1;
}

bool is_vptr_store(const Node* s, bool primary_only = false) {
    const auto* e = ir::get<ir::ExprStmt>(s);
    if (e == nullptr) return false;
    const auto* a = ir::get<ir::Assign>(e->expr);
    if (a == nullptr || a->op) return false;
    const auto* sel = ir::get<ir::Select>(strip(a->target));
    const std::string owner = sel != nullptr && sel->sym ? sel->sym->owner.value_or("") : std::string();
    return sel != nullptr && sel->sym->name == "f_0" && (owner == "?vptr" || (!primary_only && owner == "?vptr2"));
}


Node* Recoverer::method_node(Fn& f) {
    auto* m = ir::get<ir::MethodDecl>(f.tree);
    Cls& cls = classes_[f.this_cls.value_or(f.cls)];
    sub_object_ = f.this_cls;
    sub_object_of_ = f.cls;
    sub_object_at_ = f.this_disp;
    struct Reset {
        std::optional<std::size_t>& slot;
        ~Reset() { slot.reset(); }
    } reset{sub_object_};
    Ctx ctx;
    ctx.fn = &f;
    ctx.cls = &cls;
    const auto* p0 = m->params.empty() ? nullptr : ir::get<ir::Param>(m->params[0]);
    // (a function that never names its object: it is in its register: it has no first parameter, or its first is the second register's)
    ir::SymP ecx_object;
    if (f.ecx_object)
        for (Node* n : ir::walk(f.tree))
            if (const auto* nm = ir::get<ir::Name>(n); nm != nullptr && nm->sym && nm->sym->name == "in_ECX") { ecx_object = nm->sym; break; }
    const bool implicit_this = p0 == nullptr || ecx_object || f.ecx_object || (pointer_ == 8 && p0->sym && p0->sym->name == "param_2");
    // (the object's register given another value in the body -- ECX reused for the next call's object -- is a variable, not `this`:
    // a local the object starts in, its uses through it as the program makes them)
    ir::SymP object_local;
    if (p0 != nullptr && !implicit_this && p0->sym)
        for (Node* n : ir::walk(f.tree))
            if (const auto* a = ir::get<ir::Assign>(n))
                if (const auto* t = ir::get<ir::Name>(strip(a->target)); t != nullptr && t->sym && t->sym->name == p0->sym->name) object_local = p0->sym;
    // (nor is one whose place the body takes: `&this` is no address; the local's is)
    if (p0 != nullptr && !implicit_this && p0->sym && !object_local)
        for (Node* n : ir::walk(f.tree))
            if (const auto* u = ir::get<ir::Unary>(n); u != nullptr && u->op == "&" && !u->postfix)
                if (const auto* t = ir::get<ir::Name>(strip(u->x)); t != nullptr && t->sym && t->sym->name == p0->sym->name) object_local = p0->sym;
    // (the object in its register, `this` in the decompiler's text, given another value in the body -- ECX reused, its low byte
    // included -- is a variable, `self`, that starts as the object; a copy of the object into itself is no such value)
    bool self_local = false;
    if (!object_local) {
        const auto is_object = [&](const Node* x) {   // (`this`, or the register the object is in)
            x = strip(x);
            while (const auto* cs = ir::get<ir::Cast>(x)) x = strip(cs->x);
            const auto* nm = ir::get<ir::Name>(x);
            return ir::is<ir::This>(x) || (nm != nullptr && nm->sym && (nm->sym->name == "this" || (ecx_object && nm->sym->name == ecx_object->name)));
        };
        TypeP self_type;
        for (Node* n : ir::walk(f.tree)) {
            if (const auto* a = ir::get<ir::Assign>(n); a != nullptr && is_object(a->target) && !is_object(a->value))
                self_type = strip(a->target)->type ? strip(a->target)->type : class_ptr(f.this_cls.value_or(f.cls));
            if (const auto* u = ir::get<ir::Unary>(n); u != nullptr && u->op == "&" && !u->postfix && is_object(u->x))   // (or whose place it takes: the slot the object came in, kept as a local)
                self_type = strip(u->x)->type ? strip(u->x)->type : class_ptr(f.this_cls.value_or(f.cls));
        }
        if (self_type) {
            object_local = ir::make_sym(ir::SymKind::Local, "self", std::nullopt, false, self_type);
            for (Node* n : ir::walk(f.tree))
                if (const auto* nm = ir::get<ir::Name>(n); ir::is<ir::This>(n) || (nm != nullptr && nm->sym && (nm->sym->name == "this" || (ecx_object && nm->sym->name == ecx_object->name)))) n->kind = ir::Name{object_local};
            self_local = true;
        }
    }
    if (p0 != nullptr && !implicit_this && !object_local && !self_local) {
        ctx.this_sym = p0->sym;
        ctx.this_type = p0->type;
    } else if (ecx_object) {
        ctx.this_sym = ecx_object;
    } else {
        ctx.this_sym = ir::make_sym(ir::SymKind::Param, "this_", std::nullopt, false);
    }
    // (`self + 1`: one of the program's structures on, which is not one of the class's objects on: in bytes, before the object is `this`)
    for (Node* n : ir::walk(f.tree)) {
        const auto* sum = ir::get<ir::Binary>(n);
        if (sum == nullptr || (sum->op != "+" && sum->op != "-") || !is_name(strip(sum->left), ctx.this_sym->name)) continue;
        const auto* nm = ir::get<ir::Name>(strip(sum->left));
        const auto* pt = ptr_of(nm->sym->type ? nm->sym->type : strip(sum->left)->type);
        const auto* r = pt != nullptr && pt->to ? std::get_if<ir::RecordType>(&pt->to->body) : nullptr;
        const auto k = int_of(sum->right);
        if (r == nullptr || r->size <= 0 || !k) continue;
        const TypeP word = pointer_ == 4 ? ir::i32_type() : ir::class_type("int8");
        Node* bytes = mk_.binary(sum->op == "+" ? "+" : "-", mk_.cast(sum->left, word), mk_.lit(*k * static_cast<std::int64_t>(r->size), word), word);
        n->kind = mk_.cast(bytes, n->type ? n->type : nm->sym->type)->kind;
    }
    {
        Fn seen;
        strip_seh(f.tree, &seen);
        f.cleans_up = seen.eh_info != 0;
    }
    write_catches(f);
    note_tables(f.tree, ctx);
    note_passed_on(f.tree, ctx);
    // (a local given the object at the start: the object by another name; the assignments go)
    std::set<const Node*> alias_assignments;
    for (Node* n : ir::walk(f.tree)) {
        const auto* a = ir::get<ir::Assign>(n);
        if (a == nullptr || a->op) continue;
        const auto* t = ir::get<ir::Name>(strip(a->target));
        const Node* v = strip(a->value);
        while (const auto* cs = ir::get<ir::Cast>(v)) v = strip(cs->x);
        const auto* vn = ir::get<ir::Name>(v);
        if (t != nullptr && t->sym && vn != nullptr && vn->sym && (vn->sym->name == ctx.this_sym->name || ctx.aliases.contains(vn->sym->name)) && t->sym->name != ctx.this_sym->name) {
            ctx.aliases.insert(t->sym->name);
            alias_assignments.insert(n);
        }
    }
    // (a local given anything else too is a variable that starts as the object, not another name for it)
    if (!ctx.aliases.empty()) {
        std::set<std::string> other;
        for (Node* n : ir::walk(f.tree))
            if (const auto* a = ir::get<ir::Assign>(n); a != nullptr && !alias_assignments.contains(n)) {
                const Node* target = strip(a->target);   // (the local itself, through conversions and the piece of it a byte store sets)
                while (true) {
                    if (const auto* cs = ir::get<ir::Cast>(target)) target = strip(cs->x);
                    else if (const auto* sel = ir::get<ir::Select>(target); sel != nullptr && sel->obj != nullptr && sel->sym && sel->sym->name.starts_with("_")) target = strip(sel->obj);
                    else break;
                }
                if (const auto* t = ir::get<ir::Name>(target); t != nullptr && t->sym && ctx.aliases.contains(t->sym->name)) other.insert(t->sym->name);
            }
        for (Node* n : ir::walk(f.tree))   // (or whose place the body takes: its address is the local's, not the object's)
            if (const auto* u = ir::get<ir::Unary>(n); u != nullptr && u->op == "&" && !u->postfix)
                if (const auto* t = ir::get<ir::Name>(strip(u->x)); t != nullptr && t->sym && ctx.aliases.contains(t->sym->name)) other.insert(t->sym->name);
        for (const std::string& o : other) ctx.aliases.erase(o);
        std::erase_if(alias_assignments, [&](const Node* n) {
            const auto* t = ir::get<ir::Name>(strip(ir::get<ir::Assign>(n)->target));
            return other.contains(t->sym->name);
        });
    }
    const std::string flag = m->params.size() > 1 ? ir::get<ir::Param>(m->params[1])->sym->name : std::string();
    std::vector<Node*>& body = body_list(*m);
    if (ecx_object)   // (its declaration goes: it is the object)
        std::erase_if(body, [](const Node* s) { const auto* l = ir::get<ir::Local>(s); return l != nullptr && l->sym && l->sym->name == "in_ECX"; });
    for (Node*& s : body) rewrite(s, ctx);
    bool late_self = false;
    if (!object_local) {   // (whatever the rewriting left assigning to the object: the object is a variable, `self`, from there on)
        bool assigned = false;
        for (Node* s : body)
            for (Node* n : ir::walk(s)) {
                const auto* a = ir::get<ir::Assign>(n);
                const Node* place = a != nullptr ? a->target : nullptr;
                if (place == nullptr) continue;
                place = strip(place);
                while (const auto* cs = ir::get<ir::Cast>(place)) place = strip(cs->x);
                const Node* value = strip(a->value);   // (a copy of the object into itself is nothing: the writer drops it)
                while (const auto* cs = ir::get<ir::Cast>(value)) value = strip(cs->x);
                if (ir::is<ir::This>(place) && !ir::is<ir::This>(value)) assigned = true;
            }
        if (assigned) {
            const TypeP t = class_ptr(f.this_cls.value_or(f.cls));
            object_local = ir::make_sym(ir::SymKind::Local, "self", std::nullopt, false, t);
            for (Node* s : body)
                for (Node* n : ir::walk(s))
                    if (auto* sel = ir::get<ir::Select>(n); sel != nullptr && sel->obj != nullptr && ir::is<ir::This>(sel->obj)) {   // (a member of the object: through the variable, as through `this`)
                        Node* object = mk_.make(ir::Name{object_local});
                        object->type = t;
                        sel->obj = mk_.make(ir::Unary{"*", object});
                        sel->obj->type = ir::class_type(classes_[f.this_cls.value_or(f.cls)].cpp);
                    }
            for (Node* s : body)
                for (Node* n : ir::walk(s))
                    if (ir::is<ir::This>(n)) n->kind = ir::Name{object_local};
            late_self = true;
        }
    }
    if (object_local) {
        const TypeP t = !implicit_this && !self_local && !late_self && p0->type ? p0->type : object_local->type ? object_local->type : class_ptr(f.this_cls.value_or(f.cls));
        body.insert(body.begin(), mk_.make(ir::Local{object_local, t, mk_.cast(mk_.this_node(class_ptr(f.this_cls.value_or(f.cls))), t)}));
    }
    // `this` is no parameter
    if (!implicit_this && (!self_local || (p0->sym && p0->sym->name == "this"))) m->params.erase(m->params.begin());
    // a destructor: the stores of the tables split it; its own part is what comes before the second store
    if (f.role == Role::Dtor) {
        std::set<std::uint64_t> mine;   // the tables of this class: a store of any other table starts a base's part
        for (const Table& t : cls.tables) mine.insert(t.address);
        std::size_t cut = body.size();
        for (std::size_t i = 0; i < body.size() && cut == body.size(); ++i) {
            if (!is_vptr_store(body[i])) continue;
            const auto* a = ir::get<ir::Assign>(ir::get<ir::ExprStmt>(body[i])->expr);
            const auto v = a != nullptr ? int_of(a->value) : std::nullopt;
            if (v && !mine.contains(static_cast<std::uint64_t>(*v))) cut = i;
        }
        body.resize(cut);
        if (!flag.empty() && m->params.size() >= 1) m->params.erase(m->params.begin());   // (the flag of the deleting destructor)
    }
    // the stores of the table pointer, the delete a deleting destructor does, the stack cookie, the return of this
    std::vector<Node*> kept;
    for (Node* s : body) {
        if (const auto* ex = ir::get<ir::ExprStmt>(s); ex != nullptr && alias_assignments.contains(ex->expr)) continue;
        if (is_vptr_store(s)) continue;
        if (f.role == Role::Dtor && !flag.empty() && tests_delete_flag(s, flag)) continue;
        if (const auto* e = ir::get<ir::ExprStmt>(s)) {
            if (const auto* a = ir::get<ir::Assign>(e->expr); a != nullptr && !a->op) {
                const auto* v = ir::get<ir::Binary>(strip(a->value));
                if (v != nullptr && v->op == "^")
                    if (const auto* g = ir::get<ir::Name>(strip(v->left)); g != nullptr && g->sym && g->sym->kind == ir::SymKind::Global) continue;
            }
            if (ir::is<ir::Empty>(e->expr)) continue;
        }
        kept.push_back(s);
    }
    body = std::move(kept);
    // (the object given to itself -- ECX loaded again with it after a call, at any depth -- says nothing)
    for (Node* n : ir::walk(f.tree))
        if (const auto* e = ir::get<ir::ExprStmt>(n); e != nullptr && e->expr != nullptr)
            if (const auto* a = ir::get<ir::Assign>(e->expr); a != nullptr && !a->op && ir::is<ir::This>(strip(a->target))) {
                const Node* v = strip(a->value);
                while (const auto* cs = ir::get<ir::Cast>(v)) v = strip(cs->x);
                if (ir::is<ir::This>(v)) e->expr->kind = ir::Empty{};
            }
    // a table pointer used other than stored (read, compared, its address taken) is no member the class declares: the bytes at its place
    std::function<void(Node*&)> unmark = [&](Node*& n) {
        if (n == nullptr) return;
        if (const auto* sel = ir::get<ir::Select>(n); sel != nullptr && sel->sym && sel->sym->name == "f_0" &&
            (ir::is<ir::This>(strip(sel->obj)) || (ir::is<ir::Cast>(sel->obj) && ir::is<ir::This>(strip(ir::get<ir::Cast>(sel->obj)->x))))) {
            const std::string owner = sel->sym->owner.value_or("");
            if (owner == "?vptr" || owner == "?vptr2") {
                const std::int64_t off = owner == "?vptr" ? 0 : sel->sym->index.value_or(0);
                const TypeP word = scalar_of(pointer_, false);
                if (ir::is<ir::This>(sel->obj)) {
                    n = raw_access(off, word);
                } else {   // (through a base's sub-object: from that pointer)
                    Node* bytes = mk_.cast(sel->obj, ir::pointer_to(ir::class_type("uint1")));
                    Node* at = off == 0 ? bytes : mk_.binary("+", bytes, mk_.lit(off), ir::pointer_to(ir::class_type("uint1")));
                    n = mk_.unary("*", mk_.cast(at, ir::pointer_to(word)), word);
                }
                return;
            }
        }
        ir::visit(*n, [&](auto& k) { k.each_child([&](Node*& child) { unmark(child); }); });
    };
    for (Node*& s : body) unmark(s);
    for (const ir::SymP& t : ctx.temps) body.insert(body.begin(), mk_.make(ir::Local{t, t->type}));
    body.insert(body.begin(), mk_.make(ir::Comment{std::format("at {:#x}", f.va)}));   // (where the program has it: the disassembly, the original's place)
    // a constructor's calls of its bases' constructors are its initialiser list
    if (f.role == Role::Ctor) {
        std::vector<Node*> locals, rest;
        std::size_t k = 0;
        for (; k < body.size() && (ir::is<ir::Local>(body[k]) || ir::is<ir::Comment>(body[k])); ++k) locals.push_back(body[k]);
        std::vector<Node*> calls;
        for (; k < body.size(); ++k) {
            const auto* e = ir::get<ir::ExprStmt>(body[k]);
            if (e == nullptr) break;
            const ir::New* nw = ir::get<ir::New>(e->expr);
            if (nw == nullptr) {
                const auto* a = ir::get<ir::Assign>(e->expr);
                if (a != nullptr) nw = ir::get<ir::New>(a->value);
            }
            if (nw == nullptr || nw->outer == nullptr) break;
            const Node* outer = strip(nw->outer);
            while (const auto* oc = ir::get<ir::Cast>(outer)) outer = strip(oc->x);
            if (!ir::is<ir::This>(outer)) break;
            ir::CtorCall cc;
            cc.kind = "super";
            cc.sym = nw->sym;
            cc.args = nw->args;
            calls.push_back(mk_.make(std::move(cc)));
        }
        rest.assign(body.begin() + static_cast<std::ptrdiff_t>(k), body.end());
        body = calls;
        body.insert(body.end(), locals.begin(), locals.end());
        body.insert(body.end(), rest.begin(), rest.end());
    }
    // a constructor or destructor gives nothing back (the constructor's `return this` is the object)
    if (f.role == Role::Ctor || f.role == Role::Dtor)
        for (Node* n : ir::walk(f.tree))
            if (auto* r = ir::get<ir::Return>(n)) r->expr = nullptr;
    if (!body.empty() && (f.role == Role::Ctor || f.role == Role::Dtor))
        if (const auto* r = ir::get<ir::Return>(body.back()); r != nullptr && r->expr == nullptr) body.pop_back();
    if (f.role == Role::Init) {   // (the object is what the original gave back)
        for (Node* n : ir::walk(f.tree))
            if (auto* r = ir::get<ir::Return>(n)) r->expr = mk_.this_node(class_ptr(f.cls));
        body.push_back(mk_.make(ir::Return{mk_.this_node(class_ptr(f.cls))}));
    }
    return f.tree;
}



// ---------------------------------------------------------------------------------------------------------------- roles and members

static std::string shape(const Node* n, int depth);
static std::string shape_of(const Node* n) { return shape(n, 0); }

TypeP Recoverer::type_hint(const Node* n) const {
    if (n != nullptr && n->type) return n->type;
    if (const auto* nm = ir::get<ir::Name>(n); nm != nullptr && nm->sym && nm->sym->type) return nm->sym->type;
    return ir::class_type(pointer_ == 4 ? "xunknown4" : "xunknown8");
}

std::optional<std::size_t> Recoverer::class_of_pointer(const TypeP& t) const {
    const auto* p = ptr_of(t);
    const auto* c = p != nullptr && p->to ? std::get_if<ir::ClassType>(&p->to->body) : nullptr;
    if (c == nullptr) return std::nullopt;
    for (std::size_t i = 0; i < classes_.size(); ++i)
        if (classes_[i].cpp == c->name) return i;
    return std::nullopt;
}

// A virtual function's name: `vf<slot>`, and when classes of other families use the slot too (a second base), the introducing class's first.
std::string Recoverer::member_name(const std::pair<std::size_t, std::size_t>& family) const {
    if (const auto named = family_names_.find(family); named != family_names_.end()) return named->second;
    const auto it = slot_families_.find(family.second);
    if (it != slot_families_.end() && it->second.size() > 1) {
        const std::string& leaf = classes_[family.first].leaf;
        const bool shared = std::count_if(classes_.begin(), classes_.end(), [&](const Cls& k) { return k.leaf == leaf; }) > 1;   // (two classes of one name: told apart by their place in the model)
        return shared ? std::format("{}{}_vf{}", leaf, family.first, family.second) : std::format("{}_vf{}", leaf, family.second);
    }
    return std::format("vf{}", family.second);
}

// A derived class's table for a base's sub-object holds a thunk where it overrides a function of the base: the thunk takes the base's
// `this` back to the derived class's and goes to the function that is the override. That function is the derived class's.
void Recoverer::thunk_overrides() {
    for (std::size_t i = 0; i < classes_.size(); ++i) {
        Cls& k = classes_[i];
        for (const Table& t : k.tables) {
            if (t.offset == 0 || !t.for_base) continue;
            std::optional<std::size_t> base;
            for (const cx::BaseClass& bc : k.bases)
                if (bc.name == *t.for_base) base = class_named(bc.decorated);
            if (!base) continue;
            for (std::size_t s = 0; s < t.slots.size() && s < classes_[*base].family.size(); ++s) {
                const auto f = fn_at_.find(static_cast<Va>(t.slots[s]));
                if (env::get("CB_CPP_L2_TRACE").has_value())
                    std::fprintf(stderr, "cpp_l2: secondary table of %s slot %zu va=%llx %s role=%d\n", k.cpp.c_str(), s, static_cast<unsigned long long>(t.slots[s]),
                                 f == fn_at_.end() ? "(no function)" : fns_[f->second].name.c_str(), f == fn_at_.end() ? -1 : static_cast<int>(fns_[f->second].role));
                if (f == fn_at_.end() || fns_[f->second].role != Role::Free) continue;
                if (env::get("CB_CPP_L2_TRACE").value_or("") == "2")
                    for (const Node* st : ir::statements(ir::get<ir::MethodDecl>(fns_[f->second].tree)->body)) std::fprintf(stderr, "cpp_l2:   thunk? %s\n", shape_of(st).c_str());
                const auto* m = ir::get<ir::MethodDecl>(fns_[f->second].tree);
                if (m == nullptr || m->params.empty()) continue;
                const std::string p0 = ir::get<ir::Param>(m->params[0])->sym->name;
                // its whole body: a call whose first argument is the object moved back by the table's offset
                std::optional<Va> go;
                std::size_t calls = 0;
                for (Node* n : ir::walk(fns_[f->second].tree))
                    if (const auto* c = ir::get<ir::Call>(n); c != nullptr && !c->args.empty()) {
                        const Node* a0 = strip(c->args[0]);
                        while (const auto* cs = ir::get<ir::Cast>(a0)) a0 = strip(cs->x);
                        const auto* b = ir::get<ir::Binary>(a0);
                        if (b != nullptr && (b->op == "+" || b->op == "-") && is_name(b->left, p0)) {
                            const auto off = int_of(b->right);
                            if (off && (b->op == "+" ? -*off : *off) == t.offset) {
                                go = callee(c->target);
                                ++calls;
                            }
                        }
                    }
                const bool thunk = calls == 1 && go && ir::walk(fns_[f->second].tree).size() <= 24 && fn_at_.contains(*go) && fns_[fn_at_.at(*go)].role == Role::Free;
                Fn& impl = thunk ? fns_[fn_at_.at(*go)] : fns_[f->second];
                if (!thunk) {   // (the function itself is the override: it takes the base's `this`)
                    impl.this_cls = base;
                    impl.this_disp = t.offset;
                }
                impl.role = Role::Virtual;
                impl.cls = i;
                impl.secondary = true;
                impl.decl = k.sec_decls.size();
                k.sec_decls.push_back({s, true, false, static_cast<std::uint64_t>(impl.va), classes_[*base].family[s]});
                if (thunk) fns_[f->second].role = Role::Thunk;
            }
        }
    }
}

// A constructor the compiler put into the function that allocates the object (it stores a class's table into the fresh memory, after the
// calls of its bases' constructors, and goes on with the class's own work): the statements from the first of those calls to the end of the
// block are the constructor, written as a function of its own that takes the object, and the place of them is a call of it. The same
// statements at another place make the same constructor (a class has one).
// An object in a function's frame whose constructor the compiler copied into it: the engine sees a variable that is given a table, and one variable per
// member, set and never read (the object's functions read them). They are one piece of the frame again: from the variable with the table to the next one
// that is something else.
// A function with a variable number of arguments (`void note(int level, const char *format, ...)`): its callers give it different numbers of them, and of the last
// it knows only where that is, which is where the list begins: behind the last one with a name. The decompiler made a parameter of the first in the list, as wide as
// anything said of it, which was one byte: every caller cut what it gave there to that, and the rest was no argument at all (`note` of testdata/native_cpp/lists.cpp).
void Recoverer::open_lists() {
    if (pointer_ != 4) return;
    std::map<Va, std::pair<std::size_t, std::size_t>> given;   // the fewest and the most arguments each function is called with
    for (const Fn& f : fns_)
        for (Node* n : ir::walk(f.tree))
            if (const auto* c = ir::get<ir::Call>(n); c != nullptr && c->target != nullptr)
                if (const auto to = callee(c->target)) {
                    const auto [at, fresh] = given.try_emplace(*to, c->args.size(), c->args.size());
                    if (fresh) continue;
                    at->second.first = std::min(at->second.first, c->args.size());
                    at->second.second = std::max(at->second.second, c->args.size());
                }
    for (Fn& f : fns_) {
        auto* m = ir::get<ir::MethodDecl>(f.tree);
        const auto calls = given.find(f.va);
        if (m == nullptr || calls == given.end() || f.role != Role::Free || f.printf || f.ecx_object || f.synthetic || !f.thunk_to.empty()) continue;
        const auto [fewest, most] = calls->second;
        const auto symbol = [&](std::size_t k) {
            const auto* p = ir::get<ir::Param>(m->params[k]);
            return p != nullptr ? p->sym : ir::SymP();
        };
        struct Uses {
            std::size_t all = 0, by_address = 0;
        };
        std::map<std::string, Uses> uses;
        for (Node* n : ir::walk(f.tree)) {
            if (const auto* nm = ir::get<ir::Name>(n); nm != nullptr && nm->sym) ++uses[nm->sym->name].all;
            const auto* u = ir::get<ir::Unary>(n);
            const auto* of = u != nullptr && u->op == "&" && !u->postfix ? ir::get<ir::Name>(strip(u->x)) : nullptr;
            if (of != nullptr && of->sym) ++uses[of->sym->name].by_address;
            if (const auto* at = ir::get<ir::AddressOf>(n); at != nullptr && at->sym) ++uses[at->sym->name].all, ++uses[at->sym->name].by_address;
        }
        std::size_t named = m->params.size();
        while (named > 0 && (!symbol(named - 1) || !uses.contains(symbol(named - 1)->name))) --named;
        if (named < 2 || !symbol(named - 2)) continue;
        --named;   // (the last that is used is where the list begins)
        const ir::SymP first = symbol(named), before = symbol(named - 1);
        const Uses& of_first = uses.at(first->name);
        // (one read by its name too is the list's first only where a caller gives more than it has parameters)
        if (fewest == most || fewest < named || of_first.by_address == 0 || (of_first.all != of_first.by_address && most <= m->params.size())) continue;
        const TypeP word = ir::i32_type(), declared = ir::get<ir::Param>(m->params[named])->type, type = declared ? declared : word;
        const auto place = [&] {
            return mk_.binary("+", mk_.cast(mk_.unary("&", mk_.name(before, before->type), ir::pointer_to(before->type ? before->type : word)), word), mk_.lit(4, word), word);
        };
        std::vector<Node*> addresses, values;
        std::set<const Node*> settled;
        for (Node* n : ir::walk(f.tree)) {
            const auto* u = ir::get<ir::Unary>(n);
            const auto* at = ir::get<ir::AddressOf>(n);
            if (u != nullptr && u->op == "&" && !u->postfix && is_name(u->x, first->name)) addresses.push_back(n), settled.insert(strip(u->x));
            if (at != nullptr && at->sym && at->sym->name == first->name) addresses.push_back(n);
        }
        for (Node* n : ir::walk(f.tree))
            if (ir::is<ir::Name>(n) && is_name(n, first->name) && !settled.contains(n)) values.push_back(n);
        for (Node* n : addresses) n->kind = mk_.cast(place(), n->type ? n->type : ir::pointer_to(type))->kind;
        for (Node* n : values) n->kind = mk_.unary("*", mk_.cast(place(), ir::pointer_to(type)), type)->kind;
        m->params.resize(named);
        ir::get<ir::Param>(m->params.back())->mods.emplace_back("open");   // (`...` is written behind it)
        f.open_list = true;
    }
}

void Recoverer::gather_frame_objects() {
    if (pointer_ != 4) return;
    const auto place_of = [](const std::string& name) -> std::optional<std::int64_t> {
        const std::size_t at = name.rfind("Stack_");
        if (at == std::string::npos) return std::nullopt;
        char* end = nullptr;
        const std::int64_t v = std::strtoll(name.c_str() + at + 6, &end, 16);
        return end != nullptr && *end == '\0' ? std::optional(v) : std::nullopt;
    };
    for (Fn& f : fns_) {
        auto* m = ir::get<ir::MethodDecl>(f.tree);
        if (m == nullptr || f.role != Role::Free || f.printf || !f.thunk_to.empty()) continue;
        struct Var {
            ir::SymP sym;
            TypeP type;
            bool table = false, read = false, address = false;
        };
        std::map<std::int64_t, Var, std::greater<>> vars;   // (by place, the frame's lowest address first)
        bool twice = false;
        for (const Node* n : ir::walk(f.tree))
            if (const auto* l = ir::get<ir::Local>(n); l != nullptr && l->sym)
                if (const auto at = place_of(l->sym->name)) {
                    twice = twice || vars.contains(*at) || l->init != nullptr;
                    vars[*at] = Var{l->sym, l->type};
                }
        if (twice || vars.empty()) continue;
        const auto var_of = [&](const Node* x) -> Var* {
            const auto* nm = ir::get<ir::Name>(strip(x));
            const auto at = nm != nullptr && nm->sym ? place_of(nm->sym->name) : std::nullopt;
            const auto it = at ? vars.find(*at) : vars.end();
            return it != vars.end() && it->second.sym->name == nm->sym->name ? &it->second : nullptr;
        };
        std::set<const Node*> settled;   // (the names that are an assignment's target or under an &)
        for (const Node* n : ir::walk(f.tree)) {
            if (const auto* e = ir::get<ir::ExprStmt>(n))
                if (const auto* a = ir::get<ir::Assign>(e->expr); a != nullptr && !a->op)
                    if (Var* v = var_of(a->target)) {
                        settled.insert(strip(a->target));
                        if (const auto c = int_of(a->value); c && by_table_.contains(static_cast<std::uint64_t>(*c))) v->table = true;
                    }
            if (const auto* u = ir::get<ir::Unary>(n); u != nullptr && u->op == "&")
                if (Var* v = var_of(u->x)) v->address = true, settled.insert(strip(u->x));
        }
        for (const Node* n : ir::walk(f.tree))
            if (ir::is<ir::Name>(n) && !settled.contains(n))
                if (Var* v = var_of(n)) v->read = true;
        std::set<std::string> gone;
        std::vector<Node*> declared;
        for (auto it = vars.begin(); it != vars.end(); ++it) {
            const auto& [top, first] = *it;
            if (!first.table || first.read || !first.address || scalar_bytes(first.type) != 4) continue;
            auto next = std::next(it);
            std::int64_t bottom = top - 4;
            while (next != vars.end() && !next->second.read && !next->second.address && !next->second.table && next->first == bottom && scalar_bytes(next->second.type) > 0) {
                bottom = next->first - (scalar_bytes(next->second.type) + 3) / 4 * 4;
                ++next;
            }
            if (next == vars.end() || next->first != bottom) continue;   // (where it ends is not known)
            const std::int64_t bytes = top - bottom;
            const TypeP room = ir::array_of(ir::class_type("uint1"));
            std::get<ir::ArrayType>(const_cast<ir::Type&>(*room).body).count = static_cast<std::uint64_t>(bytes);
            const ir::SymP object = ir::make_sym(ir::SymKind::Local, std::format("axStack_{:x}", top), std::nullopt, false, room);
            for (Node* n : ir::walk(f.tree)) {
                auto* u = ir::get<ir::Unary>(n);
                if (u != nullptr && u->op == "&" && is_name(strip(u->x), first.sym->name)) n->kind = mk_.cast(mk_.name(object, room), n->type ? n->type : ir::pointer_to(first.type))->kind;
            }
            for (auto v = it; v != next; ++v) {
                gone.insert(v->second.sym->name);
                for (Node* n : ir::walk(f.tree)) {
                    if (!ir::is<ir::Name>(n) || !is_name(n, v->second.sym->name)) continue;
                    Node* at = mk_.name(object, room);
                    if (v != it) at = mk_.binary("+", mk_.cast(at, ir::i32_type()), mk_.lit(top - v->first, ir::i32_type()), ir::i32_type());
                    n->kind = mk_.unary("*", mk_.cast(at, ir::pointer_to(v->second.type)), v->second.type)->kind;
                    n->type = v->second.type;
                }
            }
            ir::Local whole;
            whole.sym = object;
            whole.type = room;
            declared.push_back(mk_.make(std::move(whole)));
            it = std::prev(next);
        }
        if (declared.empty()) continue;
        std::vector<Node*>& body = body_list(*m);
        std::erase_if(body, [&](const Node* st) {
            const auto* l = ir::get<ir::Local>(st);
            return l != nullptr && l->sym && gone.contains(l->sym->name);
        });
        body.insert(body.begin(), declared.begin(), declared.end());
    }
}

void Recoverer::outline_inlined_constructors() {
    std::map<std::string, std::size_t> made;   // a constructor by the shape of its statements
    std::int64_t next = std::int64_t{1} << 40;
    const std::size_t count = fns_.size();
    // (the store of a class's table into the start of a pointer's object: the pointer, and which class)
    const auto table_stored = [&](const Node* st) -> std::optional<std::pair<const ir::Name*, std::size_t>> {
        const auto* e = ir::get<ir::ExprStmt>(st);
        const auto* a = e != nullptr ? ir::get<ir::Assign>(e->expr) : nullptr;
        if (a == nullptr || a->op) return std::nullopt;
        const auto v = int_of(a->value);
        if (!v) return std::nullopt;
        const auto table = by_table_.find(static_cast<std::uint64_t>(*v));
        if (table == by_table_.end()) return std::nullopt;
        const Node* target = strip(a->target);
        const Node* addr = nullptr;
        if (const auto* u = ir::get<ir::Unary>(target); u != nullptr && u->op == "*") {
            addr = strip(u->x);
        } else if (const auto* ix = ir::get<ir::Index>(target)) {
            const std::vector<Node*> idx = ir::statements(ix->index);
            if (idx.size() == 1 && int_of(idx[0]) == 0) addr = strip(ix->arr);
        } else if (const auto* sel = ir::get<ir::Select>(target); sel != nullptr && sel->sym && sel->sym->name == "f_0" && sel->obj != nullptr) {   // (`p->f_0`: the object shown as a structure, where more of it is used)
            const auto* of = ir::get<ir::Unary>(strip(sel->obj));
            if (of != nullptr && of->op == "*" && !of->postfix) addr = strip(of->x);
        }
        while (const auto* cs = ir::get<ir::Cast>(addr)) addr = strip(cs->x);
        const auto* pn = ir::get<ir::Name>(addr);
        if (pn == nullptr || !pn->sym) return std::nullopt;
        return std::make_pair(pn, table->second);
    };
    for (std::size_t fi = 0; fi < count; ++fi) {
        if (fns_[fi].role != Role::Free || fns_[fi].printf || !fns_[fi].thunk_to.empty()) continue;
        Node* tree = fns_[fi].tree;
        std::function<void(std::vector<Node*>&)> scan = [&](std::vector<Node*>& list) {
            for (std::size_t j = 0; j < list.size(); ++j) {
                Node* st = list[j];
                // nested blocks first
                if (auto* i = ir::get<ir::If>(st)) {
                    for (ir::Suite* suite : {&i->then, &i->orelse}) {
                        std::vector<Node*> inner = ir::statements(*suite);
                        scan(inner);
                        *suite = std::move(inner);
                    }
                    continue;
                }
                if (auto* b = ir::get<ir::Block>(st)) {
                    scan(b->stmts);
                    continue;
                }
                const auto body_of = [&](ir::Suite& suite) {
                    std::vector<Node*> inner = ir::statements(suite);
                    scan(inner);
                    suite = std::move(inner);
                };
                if (auto* w = ir::get<ir::While>(st)) body_of(w->body);
                if (auto* d = ir::get<ir::DoWhile>(st)) body_of(d->body);
                if (auto* fr = ir::get<ir::For>(st)) body_of(fr->body);
                if (auto* sw = ir::get<ir::Switch>(st))
                    for (Node* c : sw->cases)
                        if (auto* cs = ir::get<ir::Case>(c)) scan(cs->body);
                // the store of a class's table into the start of a pointer's object
                const auto first_store = table_stored(st);
                if (!first_store) continue;
                const ir::Name* pn = first_store->first;
                const std::string pname = pn->sym->name;
                // from the calls of the bases' constructors just before it ...
                std::size_t from = j;
                auto is_base_ctor = [&](const Node* s2) {
                    const auto* e2 = ir::get<ir::ExprStmt>(s2);
                    if (e2 == nullptr) return false;
                    const ir::Call* c2 = ir::get<ir::Call>(e2->expr);
                    if (c2 == nullptr) {
                        if (const auto* as = ir::get<ir::Assign>(e2->expr)) c2 = ir::get<ir::Call>(as->value);
                    }
                    if (c2 == nullptr || c2->args.empty() || !c2->target) return false;
                    const Node* first = strip(c2->args[0]);
                    while (const auto* cs = ir::get<ir::Cast>(first)) first = strip(cs->x);
                    if (const auto* bn = ir::get<ir::Binary>(first); bn != nullptr && bn->op == "+") first = strip(bn->left);
                    if (!is_name(first, pname)) return false;
                    const auto callee_va = callee(c2->target);
                    if (!callee_va) return false;
                    const auto it = fn_at_.find(*callee_va);
                    return it != fn_at_.end() && (fns_[it->second].role == Role::Ctor || fns_[it->second].role == Role::Init);
                };
                while (from > 0 && is_base_ctor(list[from - 1])) --from;
                // ... to the end of the block (a final `return p` is the allocating function's)
                std::size_t to = j + 1;
                while (to < list.size() && ir::is<ir::ExprStmt>(list[to])) ++to;
                // only the object is used by the statements (else: a constructor with arguments, below)
                bool alone = to == list.size() || ir::is<ir::Return>(list[to]);
                for (std::size_t k = from; k < to && alone; ++k)
                    for (const Node* n : ir::walk(list[k]))
                        if (const auto* nm = ir::get<ir::Name>(n); nm != nullptr && nm->sym && nm->sym->kind != ir::SymKind::Function && nm->sym->kind != ir::SymKind::Global &&
                                                                  nm->sym->name != pname && nm->sym->name.find("Ram0") == std::string::npos)
                            alone = false;
                // With arguments: the statements around the store that set the object's own memory, and the values they set are what the constructor was given
                std::vector<std::pair<Node*, TypeP>> given;
                std::map<std::size_t, std::size_t> given_by;   // (a statement of the list, and which of them it sets)
                const auto value_of = [](Node* s2) {
                    Node* v = const_cast<Node*>(strip(ir::get<ir::Assign>(ir::get<ir::ExprStmt>(s2)->expr)->value));
                    while (const auto* cs = ir::get<ir::Cast>(v)) v = const_cast<Node*>(strip(cs->x));
                    return v;
                };
                if (!alone) {
                    const auto sets_object = [&](const Node* s2) {
                        const auto* e2 = ir::get<ir::ExprStmt>(s2);
                        const auto* a2 = e2 != nullptr ? ir::get<ir::Assign>(e2->expr) : nullptr;
                        if (a2 == nullptr || a2->op) return false;
                        const Node* again = nullptr;   // (`*(int *)&p->f_4 = n`: that address is only the place of the store)
                        if (const auto* u = ir::get<ir::Unary>(strip(a2->target)); u != nullptr && u->op == "*" && !u->postfix) {
                            again = strip(u->x);
                            while (const auto* cs = ir::get<ir::Cast>(again)) again = strip(cs->x);
                            if (const auto* of = ir::get<ir::Unary>(again); of == nullptr || of->op != "&" || of->postfix) again = nullptr;
                        }
                        for (const Node* n : ir::walk(const_cast<Node*>(s2))) {   // (reads only, but for the store itself: no call, no other change, no local's place)
                            if (ir::is<ir::Call>(n) || ir::is<ir::New>(n) || ir::is<ir::AddressOf>(n) || (ir::is<ir::Assign>(n) && n != e2->expr)) return false;
                            if (const auto* u = ir::get<ir::Unary>(n); u != nullptr && (u->op == "++" || u->op == "--" || (u->op == "&" && n != again && !is_name(u->x, pname)))) return false;
                        }
                        const Node* place = again != nullptr ? strip(ir::get<ir::Unary>(again)->x) : strip(a2->target);
                        bool through = false;
                        while (place != nullptr) {
                            if (const auto* cs = ir::get<ir::Cast>(place)) place = strip(cs->x);
                            else if (const auto* u = ir::get<ir::Unary>(place); u != nullptr && u->op == "*" && !through) through = true, place = strip(u->x);
                            else if (const auto* ix = ir::get<ir::Index>(place); ix != nullptr && !through) through = true, place = strip(ix->arr);
                            else if (const auto* sel = ir::get<ir::Select>(place); sel != nullptr && sel->obj != nullptr && !through) place = strip(sel->obj);
                            else if (const auto* sum = ir::get<ir::Binary>(place); sum != nullptr && sum->op == "+" && through && int_of(sum->right)) place = strip(sum->left);
                            else break;
                        }
                        return through && is_name(place, pname);
                    };
                    std::set<std::size_t> bases;   // (a base with a constructor that takes nothing would be constructed by it: these statements do not call it)
                    for (std::optional<std::size_t> up = classes_[first_store->second].base; up; up = classes_[*up].base) bases.insert(*up);
                    const auto takes_nothing = [&](const Fn& f) {   // (one with arguments is not called by itself, and the class is given one that does nothing beside it)
                        const auto* c = ir::get<ir::MethodDecl>(f.tree);
                        return c == nullptr || c->params.size() < 2;
                    };
                    if (from != j || std::ranges::any_of(fns_, [&](const Fn& f) { return f.role == Role::Ctor && bases.contains(f.cls) && takes_nothing(f); })) continue;
                    while (from > 0 && sets_object(list[from - 1])) --from;
                    to = j + 1;
                    while (to < list.size() && sets_object(list[to])) ++to;
                    std::map<std::string, TypeP> types;
                    for (const Node* n : ir::walk(tree)) {
                        if (const auto* l = ir::get<ir::Local>(n); l != nullptr && l->sym) types[l->sym->name] = l->type;
                        if (const auto* p = ir::get<ir::Param>(n); p != nullptr && p->sym) types[p->sym->name] = p->type;
                    }
                    bool plain = true;
                    const auto others = [&](const Node* x) {   // (the function's own names in it)
                        std::size_t n2 = 0;
                        for (const Node* n : ir::walk(const_cast<Node*>(x)))
                            if (const auto* nm = ir::get<ir::Name>(n); nm != nullptr && nm->sym && (nm->sym->kind == ir::SymKind::Local || nm->sym->kind == ir::SymKind::Param) && nm->sym->name != pname) ++n2;
                        return n2;
                    };
                    for (std::size_t k = from; k < to && plain; ++k) {
                        if (others(list[k]) == 0) continue;
                        Node* v = value_of(list[k]);
                        const auto* nm = ir::get<ir::Name>(v);
                        const TypeP t = nm != nullptr && nm->sym && types.contains(nm->sym->name) ? types[nm->sym->name] : v->type;
                        plain = others(v) == others(list[k]) && t && (ptr_of(t) || scalar_bytes(t) > 0) && std::ranges::none_of(ir::walk(v), [&](const Node* n) { return is_name(n, pname); });
                        std::size_t g = 0;
                        while (g < given.size() && !(nm != nullptr && is_name(given[g].first, nm->sym->name))) ++g;
                        if (g == given.size()) given.emplace_back(v, t);
                        given_by[k] = g;
                    }
                    if (!plain) continue;
                }
                // the object is of the class whose table is stored last; those before it are the bases' whose constructors were inlined into its own
                std::vector<std::size_t> stored = {first_store->second};
                bool one_line = true;
                for (std::size_t k = j + 1; k < to && one_line; ++k)
                    if (const auto later = table_stored(list[k]); later && later->first->sym->name == pname) {
                        std::optional<std::size_t> up = classes_[later->second].base;
                        while (up && *up != stored.back()) up = classes_[*up].base;
                        one_line = up.has_value();
                        stored.push_back(later->second);
                    }
                if (!one_line) continue;
                std::vector<Node*> statements(list.begin() + static_cast<std::ptrdiff_t>(from), list.begin() + static_cast<std::ptrdiff_t>(to));
                std::vector<ir::SymP> own;   // (the constructor's names for what it is given: the same constructor inlined elsewhere has other names there)
                for (std::size_t g = 0; g < given.size(); ++g) own.push_back(ir::make_sym(ir::SymKind::Param, std::format("a{}", g + 1), std::nullopt, false, given[g].second));
                if (!given.empty())
                    for (std::size_t k = 0; k < statements.size(); ++k) {
                        statements[k] = ir::clone(*in_.arena, statements[k]);
                        if (const auto g = given_by.find(from + k); g != given_by.end()) *value_of(statements[k]) = *mk_.name(own[g->second], given[g->second].second);
                    }
                std::string shape_text = std::to_string(stored.back());
                for (const Node* s2 : statements) shape_text += "|" + shape(s2, 0);
                std::size_t ctor_index;
                if (const auto done = made.find(shape_text); done != made.end()) {
                    ctor_index = done->second;
                } else {
                    // a function of its own: the object is its argument
                    ir::MethodDecl m;
                    m.name = std::format("ctor_inlined_{}", made.size());
                    m.kind = "function";
                    ir::Param param;
                    param.sym = pn->sym;
                    param.type = pn->sym->type;
                    for (const Node* n : ir::walk(tree))
                        if (const auto* l = ir::get<ir::Local>(n); l != nullptr && l->sym && l->sym->name == pname) param.type = l->type;
                    m.params.push_back(mk_.make(std::move(param)));
                    for (std::size_t g = 0; g < given.size(); ++g) {
                        ir::Param more;
                        more.sym = own[g];
                        more.type = given[g].second;
                        m.params.push_back(mk_.make(std::move(more), given[g].second));
                    }
                    m.body = std::move(statements);
                    Fn f;
                    f.name = *m.name;
                    f.va = next++;
                    f.tree = mk_.make(std::move(m));
                    f.role = Role::Ctor;
                    f.cls = stored.back();
                    f.idiomatic = stored.size() == 1;
                    f.synthetic = true;
                    f.stores = stored;
                    ctor_index = fns_.size();
                    name_va_[f.name] = f.va;
                    fn_at_[f.va] = ctor_index;
                    made[shape_text] = ctor_index;
                    fns_.push_back(std::move(f));
                }
                // the place of them: a call of the constructor on the object
                ir::Call call;
                call.target = mk_.name(ir::make_sym(ir::SymKind::Function, fns_[ctor_index].name, std::nullopt, true), ir::any_type());
                call.args.push_back(mk_.name(pn->sym, pn->sym->type));
                for (const auto& [value, type] : given) call.args.push_back(value);
                Node* replacement = mk_.make(ir::ExprStmt{mk_.make(std::move(call), pn->sym->type)});
                list.erase(list.begin() + static_cast<std::ptrdiff_t>(from), list.begin() + static_cast<std::ptrdiff_t>(to));
                list.insert(list.begin() + static_cast<std::ptrdiff_t>(from), replacement);
                j = from;
            }
        };
        auto* m = ir::get<ir::MethodDecl>(tree);
        std::vector<Node*>& body = body_list(*m);
        scan(body);
    }
}

// What a function that only hands on, `jmp f` or `call f / jmp g` (in a frame where nothing is optimised), hands on to. None: it does more.
std::vector<Va> Recoverer::stub_targets(Va va) const {
    std::vector<Va> out;
    const auto code = in_.image->read_rva(static_cast<std::uint64_t>(va) - base_, 40);
    if (!code) return out;
    const auto& b = *code;
    std::size_t at = 0;
    constexpr std::uint8_t kFrame[] = {0x55, 0x8B, 0xEC, 0x53, 0x56, 0x57};   // (push ebp / mov ebp, esp / push ebx / push esi / push edi)
    if (b.size() > sizeof kFrame && std::equal(std::begin(kFrame), std::end(kFrame), b.begin())) at = sizeof kFrame;
    for (; at + 5 <= b.size() && (b[at] == 0xE8 || b[at] == 0xE9); at += 5) {
        const auto by = static_cast<std::int32_t>(static_cast<std::uint32_t>(b[at + 1]) | static_cast<std::uint32_t>(b[at + 2]) << 8 | static_cast<std::uint32_t>(b[at + 3]) << 16 | static_cast<std::uint32_t>(b[at + 4]) << 24);
        if (at != 0 && b[at] == 0xE9 && by == 0 && b[0] == 0x55) break;   // (to the frame's end)
        out.push_back(static_cast<Va>(static_cast<std::int64_t>(va) + static_cast<std::int64_t>(at) + 5 + by));
        if (b[at] == 0xE9) break;
    }
    return out;
}

// The functions the C runtime runs before main: a table of their addresses between two zeros, each of which hands on to what makes one object.
void Recoverer::find_starts() {
    if (!of_the_time_ || pointer_ != 4 || in_.image == nullptr) return;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> code;
    for (const formats::pe::Section& s : in_.image->sections())
        if (s.is_code()) code.emplace_back(base_ + s.virtual_address, base_ + s.virtual_address + s.virtual_size);
    const auto in_code = [&](std::uint64_t va) { return std::ranges::any_of(code, [&](const auto& c) { return va >= c.first && va < c.second; }); };
    std::vector<Va> best;
    for (const formats::pe::Section& s : in_.image->sections()) {
        if (s.is_code() || s.name == ".rsrc" || s.name == ".reloc") continue;
        const ByteView d = in_.image->section_data(s);
        std::vector<Va> run;
        for (std::size_t i = 0; i + 4 <= d.size(); i += 4) {
            const std::uint32_t v = static_cast<std::uint32_t>(d[i]) | static_cast<std::uint32_t>(d[i + 1]) << 8 | static_cast<std::uint32_t>(d[i + 2]) << 16 | static_cast<std::uint32_t>(d[i + 3]) << 24;
            if (in_code(v) && !stub_targets(static_cast<Va>(v)).empty()) {
                run.push_back(static_cast<Va>(v));
                continue;
            }
            if (v == 0 && run.size() > best.size()) best = run;
            run.clear();
        }
    }
    for (const Va start : best) {
        started_.emplace(start, start);
        for (const Va a : stub_targets(start)) {
            started_.emplace(a, start);
            for (const Va b : stub_targets(a)) started_.emplace(b, start);
        }
    }
    if (env::get("CB_CPP_L2_TRACE").has_value()) std::fprintf(stderr, "cpp_l2: %zu functions run before main\n", best.size());
}

// A method of a class without a table that only the functions before main call, on an object at a fixed place, and that gives its object back: a constructor.
void Recoverer::constructors_of_static_objects() {
    if (started_.empty()) return;
    const auto bare = [](const Node* x) {
        x = strip(x);
        while (const auto* cs = ir::get<ir::Cast>(x)) x = strip(cs->x);
        return x;
    };
    std::set<Va> made, elsewhere;
    for (const Fn& f : fns_)
        for (const Node* n : ir::walk(f.tree)) {
            const auto* c = ir::get<ir::Call>(n);
            const auto to = c != nullptr && c->target != nullptr ? callee(c->target) : std::nullopt;
            if (!to) continue;
            const auto place = c->args.empty() ? std::nullopt : int_of(bare(c->args[0]));
            (started_.contains(f.va) && place && in_block(static_cast<std::uint64_t>(*place)) ? made : elsewhere).insert(*to);
        }
    std::set<std::pair<std::size_t, std::size_t>> taken;   // (a class's constructors, by how many arguments they take)
    std::size_t found = 0;
    for (Fn& f : fns_) {
        if (f.role != Role::Method || !classes_[f.cls].plain || !made.contains(f.va) || elsewhere.contains(f.va)) continue;
        const auto* m = ir::get<ir::MethodDecl>(f.tree);
        const auto* object = m != nullptr && !m->params.empty() ? ir::get<ir::Param>(m->params[0]) : nullptr;
        if (object == nullptr || !object->sym) continue;
        std::size_t returns = 0, others = 0;
        for (const Node* n : ir::walk(f.tree))
            if (const auto* r = ir::get<ir::Return>(n)) ++(r->expr != nullptr && is_name(bare(r->expr), object->sym->name) ? returns : others);
        if (returns == 0 || others != 0 || !taken.emplace(f.cls, m->params.size()).second) continue;
        f.role = Role::Ctor;
        f.idiomatic = true;
        f.member = classes_[f.cls].leaf;
        classes_[f.cls].has_ctor = true;
        ++found;
    }
    if (env::get("CB_CPP_L2_TRACE").has_value()) std::fprintf(stderr, "cpp_l2: %zu constructors of classes without a table\n", found);
}

// Whether the constructor `f` can be told from those its class has (`others`, which it joins then): by how many arguments it takes, or by the types of
// them, one of which is made another where they are the same.
bool Recoverer::tell_apart(Fn& f, std::vector<Fn*>& others) {
    const auto* mine = ir::get<ir::MethodDecl>(f.tree);
    const auto same = [&] {
        return std::ranges::find_if(others, [&](const Fn* o) {
            const auto* m = ir::get<ir::MethodDecl>(o->tree);
            if (m->params.size() != mine->params.size()) return false;
            for (std::size_t p = 1; p < m->params.size(); ++p) {   // (the first is the object)
                const auto* x = ir::get<ir::Param>(m->params[p]);
                const auto* y = ir::get<ir::Param>(mine->params[p]);
                if (x == nullptr || y == nullptr || !x->type || !y->type || !(*x->type == *y->type)) return false;
            }
            return true;
        });
    };
    const TypeP others_types[] = {ir::class_type("uint4"), ir::pointer_to(ir::class_type("char")), ir::pointer_to(ir::void_type())};
    for (const TypeP& t : others_types) {
        const auto clash = same();
        if (clash == others.end()) break;
        for (std::size_t p = 1; p < mine->params.size(); ++p) {
            const auto* param = ir::get<ir::Param>(mine->params[p]);
            if (param == nullptr || scalar_bytes(param->type) != pointer_ || is_float(param->type) || !takes_as(f, p, t)) continue;
            f.told_apart = (*clash)->told_apart = true;
            break;
        }
    }
    if (same() != others.end()) return false;
    others.push_back(&f);
    return true;
}

// The classes without a table whose objects functions keep in their frames (MFC's CString): what the program's unwinding tables destroy such an object with
// is its class's destructor, and a method that gives its object back and is the first called on one is a constructor.
void Recoverer::constructors_of_frame_objects() {
    if (pointer_ != 4 || in_.image == nullptr) return;
    const auto bare = [](const Node* x) {
        x = strip(x);
        while (const auto* cs = ir::get<ir::Cast>(x)) x = strip(cs->x);
        return x;
    };
    std::map<Va, std::size_t> destroys;   // (and by how many pieces)
    for (const auto& [piece, destructor] : symbols::cpp_eh::x86::destructors(*in_.image)) ++destroys[static_cast<Va>(destructor)];
    std::map<std::size_t, Fn*> ends;      // (a class's destructor)
    for (Fn& f : fns_) {
        const auto* m = ir::get<ir::MethodDecl>(f.tree);
        if (f.role != Role::Method || !classes_[f.cls].plain || m == nullptr || m->params.size() != 1 || !destroys.contains(f.va) || object_in_ecx(f.tree)) continue;
        Fn*& own = ends[f.cls];
        if (own == nullptr || destroys[f.va] > destroys[own->va]) own = &f;
    }
    if (ends.empty()) return;
    std::map<Va, std::pair<std::size_t, std::size_t>> called;   // (a method -> how often the first on an object of a frame, and how often not)
    for (const Fn& f : fns_) {
        std::set<std::string> held, begun;
        for (const Node* n : ir::walk(f.tree))
            if (const auto* l = ir::get<ir::Local>(n); l != nullptr && l->sym) held.insert(l->sym->name);
        for (const Node* n : ir::walk(f.tree)) {
            const auto* c = ir::get<ir::Call>(n);
            const auto to = c != nullptr && c->target != nullptr && !c->args.empty() ? callee(c->target) : std::nullopt;
            const auto it = to ? fn_at_.find(*to) : fn_at_.end();
            if (it == fn_at_.end() || fns_[it->second].role != Role::Method || !ends.contains(fns_[it->second].cls)) continue;
            const Node* object = bare(c->args[0]);
            const auto* at = ir::get<ir::Unary>(object);
            const auto* named = ir::get<ir::AddressOf>(object);
            const auto* nm = ir::get<ir::Name>(at != nullptr && at->op == "&" ? bare(at->x) : object);
            const ir::SymP sym = named != nullptr ? named->sym : nm != nullptr ? nm->sym : ir::SymP();
            if (!sym || !held.contains(sym->name) || sym->name.find("Stack_") == std::string::npos) continue;
            auto& [first, later] = called[*to];
            ++(begun.insert(sym->name).second ? first : later);
        }
    }
    std::map<std::size_t, std::vector<Fn*>> constructors;
    std::size_t found = 0;
    for (Fn& f : fns_) {
        if (f.role == Role::Ctor && ends.contains(f.cls)) constructors[f.cls].push_back(&f);
    }
    for (Fn& f : fns_) {
        const auto seen = called.find(f.va);
        if (f.role != Role::Method || !ends.contains(f.cls) || ends.at(f.cls) == &f || seen == called.end() || seen->second.first <= seen->second.second) continue;
        const auto* m = ir::get<ir::MethodDecl>(f.tree);
        const auto* object = m != nullptr && !m->params.empty() ? ir::get<ir::Param>(m->params[0]) : nullptr;
        if (object == nullptr || !object->sym || object_in_ecx(f.tree)) continue;
        std::size_t returns = 0, others = 0;
        for (const Node* n : ir::walk(f.tree))
            if (const auto* r = ir::get<ir::Return>(n)) ++(r->expr != nullptr && is_name(bare(r->expr), object->sym->name) ? returns : others);
        if (returns == 0 || others != 0 || !tell_apart(f, constructors[f.cls])) continue;
        f.role = Role::Ctor;
        f.idiomatic = true;
        f.member = classes_[f.cls].leaf;
        classes_[f.cls].has_ctor = true;
        ++found;
    }
    // ---- the destructors: what one leaves in EAX is no result
    std::set<Va> gone;
    for (const auto& [cls, f] : ends) gone.insert(f->va);
    const auto ends_one = [&](const Node* x) {
        const auto* c = x != nullptr ? ir::get<ir::Call>(bare(x)) : nullptr;
        const auto to = c != nullptr && c->target != nullptr ? callee(c->target) : std::nullopt;
        return to && gone.contains(*to) ? *to : Va{0};
    };
    for (Fn& f : fns_)
        for (Node* n : ir::walk(f.tree))
            if (auto* e = ir::get<ir::ExprStmt>(n); e != nullptr && e->expr != nullptr)
                if (const auto* a = ir::get<ir::Assign>(strip(e->expr)); a != nullptr && !a->op && ends_one(a->value) != 0) e->expr = const_cast<Node*>(bare(a->value));
    std::map<Va, std::size_t> given;   // (and one whose result is read for all that stays what it was)
    for (const Fn& f : fns_) {
        std::set<const Node*> alone;
        for (const Node* n : ir::walk(f.tree))
            if (const auto* e = ir::get<ir::ExprStmt>(n); e != nullptr && ends_one(e->expr) != 0) alone.insert(bare(e->expr));
        for (const Node* n : ir::walk(f.tree))
            if (ir::is<ir::Call>(n) && !alone.contains(n))
                if (const Va to = ends_one(n); to != 0) ++given[to];
    }
    std::size_t destructors = 0;
    for (const auto& [cls, f] : ends) {
        if (given.contains(f->va)) {
            if (env::get("CB_CPP_L2_TRACE").has_value()) std::fprintf(stderr, "cpp_l2: the destructor %s gives something back in %zu places\n", f->name.c_str(), given[f->va]);
            continue;
        }
        f->role = Role::Dtor;
        f->member = "~" + classes_[cls].leaf;
        ++destructors;
    }
    if (env::get("CB_CPP_L2_TRACE").has_value()) std::fprintf(stderr, "cpp_l2: %zu destructors and %zu constructors of classes without a table, by the objects in frames\n", destructors, found);
}

// The objects outside the functions, `CWnd wndTop(0);`: each comes from the engine as the function that makes it before main. The definition is written in its
// place, and what the compiler makes of it -- that function, and the one that destroys the object at the end -- is not.
void Recoverer::static_objects() {
    if (started_.empty()) return;
    const auto bare = [](const Node* x) {
        x = strip(x);
        while (const auto* cs = ir::get<ir::Cast>(x)) x = strip(cs->x);
        return x;
    };
    const auto hands_on = [&](Va va) { return started_.contains(va) && !stub_targets(va).empty(); };   // (`sub_02FC10(); sub_02FD00();`, where nothing is optimised)
    std::set<Va> called;
    for (const Fn& f : fns_)
        for (const Node* n : ir::walk(f.tree))
            if (const auto* c = ir::get<ir::Call>(n); c != nullptr && c->target != nullptr && !hands_on(f.va))
                if (const auto to = callee(c->target)) called.insert(*to);
    const auto only = [&](const Fn& f) -> std::vector<const Node*> {   // (its statements, without the notes and the variables nothing starts)
        std::vector<const Node*> out;
        for (const Node* st : ir::statements(ir::get<ir::MethodDecl>(f.tree)->body)) {
            const auto* l = ir::get<ir::Local>(st);
            if (!ir::is<ir::Comment>(st) && !ir::is<ir::Empty>(st) && (l == nullptr || l->init != nullptr)) out.push_back(st);
        }
        return out;
    };
    const auto names_a_local = [](const Node* x) {
        for (const Node* n : ir::walk(const_cast<Node*>(x)))
            if (const auto* nm = ir::get<ir::Name>(n); nm != nullptr && nm->sym && (nm->sym->kind == ir::SymKind::Local || nm->sym->kind == ir::SymKind::Param)) return true;
        return false;
    };
    std::set<std::uint64_t> places;
    std::size_t values = 0;
    for (Fn& f : fns_) {
        const auto start = started_.find(f.va);
        const auto* m = ir::get<ir::MethodDecl>(f.tree);
        if (start == started_.end() || f.role != Role::Free || m == nullptr || !m->params.empty() || called.contains(f.va)) continue;
        const std::vector<const Node*> body = only(f);
        if (body.empty() || body.size() > 2) continue;
        const auto* last = body.size() == 2 ? ir::get<ir::Return>(body[1]) : nullptr;
        if (body.size() == 2 && (last == nullptr || (last->expr != nullptr && !ir::is<ir::Name>(bare(last->expr))))) continue;
        const auto* e = ir::get<ir::ExprStmt>(body[0]);
        const auto* r = ir::get<ir::Return>(body[0]);
        const Node* value = bare(e != nullptr ? e->expr : r != nullptr ? r->expr : nullptr);
        const auto* as = ir::get<ir::Assign>(value);
        const auto* target = as != nullptr && !as->op ? ir::get<ir::Name>(strip(as->target)) : nullptr;
        if (as != nullptr && (target == nullptr || !target->sym)) continue;
        if (target != nullptr && target->sym->kind == ir::SymKind::Global) {   // (a variable that starts with what a call gives)
            const auto of = std::ranges::find_if(global_order_, [&](Node* g) { return ir::get<ir::FieldDecl>(g)->sym == target->sym; });
            if (of == global_order_.end() || names_a_local(as->value)) continue;
            auto* g = ir::get<ir::FieldDecl>(*of);
            if (g->init != nullptr || g->mods.size() != 1 || (last != nullptr && last->expr != nullptr && ir::get<ir::Name>(bare(last->expr))->sym != target->sym)) continue;
            g->init = as->value;
            g->mods.push_back(std::format("starts:{:x}", static_cast<std::uint64_t>(start->second)));
            made_by_objects_.insert(f.va);
            ++values;
            continue;
        }
        const auto* made = ir::get<ir::New>(as != nullptr ? bare(as->value) : value);
        const auto place = made != nullptr && made->outer != nullptr ? int_of(bare(made->outer)) : std::nullopt;
        if (!place || !in_block(static_cast<std::uint64_t>(*place)) || !made->sym || !made->sym->owner || names_a_local(as != nullptr ? as->value : value)) continue;
        const auto va = static_cast<std::uint64_t>(*place);
        if (!places.insert(va).second) continue;
        ir::New object;
        object.sym = made->sym;
        object.args = made->args;
        ir::FieldDecl g;
        g.type = ir::class_type(*made->sym->owner);
        g.sym = ir::make_sym(ir::SymKind::Global, std::format("data_{:x}", va), std::nullopt, true, g.type);
        g.init = mk_.make(std::move(object), g.type);
        g.mods = {std::format("at:{}:{:x}", block_sym_->name, va - block_lo_), std::format("starts:{:x}", static_cast<std::uint64_t>(start->second))};
        global_syms_[g.sym->name] = g.sym;
        objects_.push_back(mk_.make(std::move(g)));
        made_by_objects_.insert(f.va);
    }
    // (`data_43a210.~CWinApp()` alone is what the runtime is told to run at the end, and a function that does nothing but tell it that is made as well)
    const auto one_call = [&](const Fn& f) -> const ir::Call* {
        const auto* m = ir::get<ir::MethodDecl>(f.tree);
        if (f.role != Role::Free || m == nullptr || !m->params.empty() || called.contains(f.va) || made_by_objects_.contains(f.va)) return nullptr;
        const std::vector<const Node*> body = only(f);
        if (body.empty() || body.size() > 2 || (body.size() == 2 && !ir::is<ir::Return>(body[1]))) return nullptr;
        const auto* e = ir::get<ir::ExprStmt>(body[0]);
        const auto* r = ir::get<ir::Return>(body[0]);
        const Node* value = bare(e != nullptr ? e->expr : r != nullptr ? r->expr : nullptr);
        if (const auto* as = ir::get<ir::Assign>(value)) value = bare(as->value);
        return ir::get<ir::Call>(value);
    };
    std::set<Va> ends;
    for (const Fn& f : fns_) {
        const auto* c = one_call(f);
        if (c == nullptr || !c->sym || !c->sym->name.starts_with("~") || c->target == nullptr) continue;
        const Node* object = bare(c->target);
        if (const auto* u = ir::get<ir::Unary>(object); u != nullptr && u->op == "&") object = bare(u->x);
        const auto* g = ir::get<ir::Name>(object);
        auto at = int_of(object);
        if (!at && g != nullptr && g->sym && g->sym->name.starts_with("g")) at = text::parse_int<std::int64_t>(std::string_view(g->sym->name).substr(1), 16);
        if (at && places.contains(static_cast<std::uint64_t>(*at))) ends.insert(f.va);
    }
    made_by_objects_.insert(ends.begin(), ends.end());
    for (const Fn& f : fns_) {
        const auto* c = started_.contains(f.va) ? one_call(f) : nullptr;
        if (c == nullptr || c->args.size() != 1) continue;
        const Node* given = bare(c->args[0]);
        const auto at = int_of(given) ? int_of(given) : ir::is<ir::Name>(given) ? std::optional<std::int64_t>(callee(given)) : std::nullopt;
        if (at && ends.contains(static_cast<Va>(*at))) made_by_objects_.insert(f.va);
    }
    for (const Fn& f : fns_)
        if (hands_on(f.va) && !made_by_objects_.contains(f.va) && f.role == Role::Free &&
            std::ranges::all_of(stub_targets(f.va), [&](Va to) { return made_by_objects_.contains(to) || !fn_at_.contains(to); }) &&
            std::ranges::any_of(stub_targets(f.va), [&](Va to) { return made_by_objects_.contains(to); }))
            made_by_objects_.insert(f.va);
    if (env::get("CB_CPP_L2_TRACE").has_value())
        std::fprintf(stderr, "cpp_l2: %zu objects outside the functions, %zu variables that start with a value worked out, %zu functions that end an object\n", objects_.size(), values, ends.size());
}

void Recoverer::finish_roles() {
    thunk_overrides();
    for (const Cls& k : classes_)
        for (const Decl& d : k.decls) {
            slot_families_[d.slot].insert(d.family);
            ++family_weight_[d.family];
        }
    for (const Cls& k : classes_)
        for (const Decl& d : k.sec_decls) slot_families_[d.slot].insert(d.family);
    // a constructor that stores several tables did a base's too: a method that does all
    // (unless those bases have no constructor of their own: each table stored on the way is what the constructor C++ makes for them stores)
    std::set<std::size_t> constructed;
    for (const Fn& f : fns_) {   // (one taken out of a function that inlined it, with arguments: a derived class's constructor has it inlined as well, and starts from nothing)
        const auto* m = ir::get<ir::MethodDecl>(f.tree);
        if (f.role == Role::Ctor && !(f.synthetic && m != nullptr && m->params.size() > 1)) constructed.insert(f.cls);
    }
    const auto implicit_bases = [&](const Fn& f) {
        if (f.stores.size() < 2 || f.stores.back() != f.cls) return false;
        std::size_t next = f.stores.size() - 1;   // (from the class up its bases: the stores, last to first, are of classes on that way)
        for (std::optional<std::size_t> at = classes_[f.cls].base; at; at = classes_[*at].base) {
            if (constructed.contains(*at)) return false;
            if (next > 0 && f.stores[next - 1] == *at) --next;
        }
        return next == 0;
    };
    for (Fn& f : fns_) {
        if (f.role == Role::Ctor) {
            f.idiomatic = f.stores.size() == 1 || implicit_bases(f);
            if (!f.idiomatic) f.role = Role::Init;
        }
    }
    // The table's deleting destructor with the destructor copied into it (it tests the flag), and the destructor itself beside it: a function no
    // table holds, of the same class, that calls nothing the other does not. The compiler makes the first of the second: the second is the source's.
    {
        const auto calls = [&](const Fn& f) {
            std::set<Va> out;
            for (const Node* n : ir::walk(f.tree))
                if (const auto* c = ir::get<ir::Call>(n))
                    if (const auto v = callee(c->target)) out.insert(*v);
            return out;
        };
        const auto in_table = [&](const Fn& f) {
            const auto& slots = classes_[f.cls].slots;
            return std::find(slots.begin(), slots.end(), static_cast<std::uint64_t>(f.va)) != slots.end();
        };
        for (Fn& made : fns_) {
            if (made.role != Role::Dtor || !in_table(made)) continue;
            const auto* m = ir::get<ir::MethodDecl>(made.tree);
            if (m == nullptr || m->params.size() < 2) continue;
            const std::string flag = ir::get<ir::Param>(m->params[1])->sym->name;
            bool tests = false;
            for (const Node* n : ir::walk(made.tree)) tests = tests || tests_delete_flag(n, flag);
            if (!tests) continue;
            const std::set<Va> its = calls(made);
            for (const Fn& own : fns_) {
                if (&own == &made || own.role != Role::Dtor || own.cls != made.cls || in_table(own) || own.stores != made.stores) continue;
                const std::set<Va> called = calls(own);
                if (!std::includes(its.begin(), its.end(), called.begin(), called.end())) continue;
                made.role = Role::Wrapper;
                made.real_dtor = own.va;
                break;
            }
        }
    }
    // one destructor to a class: the one in the table, else the first
    std::map<std::size_t, std::size_t> dtor_of;
    for (std::size_t i = 0; i < fns_.size(); ++i) {
        if (fns_[i].role != Role::Dtor) continue;
        const auto it = dtor_of.find(fns_[i].cls);
        if (it == dtor_of.end()) {
            dtor_of[fns_[i].cls] = i;
        } else {
            const auto& slots = classes_[fns_[i].cls].slots;
            const bool mine = std::find(slots.begin(), slots.end(), static_cast<std::uint64_t>(fns_[i].va)) != slots.end();
            if (mine) {
                fns_[it->second].role = Role::Free;
                it->second = i;
            } else {
                fns_[i].role = Role::Free;
            }
        }
    }
    for (const Fn& f : fns_) {   // (a family's name: the first of its functions the description names <Class>__<method>)
        if (f.role != Role::Virtual) continue;
        const std::size_t cut = f.name.rfind("__");
        if (cut == std::string::npos || cut == 0 || cut + 2 >= f.name.size() || f.name.starts_with("sub_") || f.name.find("__vf_") != std::string::npos) continue;
        family_names_.try_emplace(decl_of(f).family, f.name.substr(cut + 2));
    }
    {   // (a name two families of one class were given is neither's: the class would declare the same method twice)
        std::map<std::size_t, std::set<std::pair<std::size_t, std::size_t>>> of_class;
        for (const Fn& f : fns_)
            if (f.role == Role::Virtual) of_class[f.cls].insert(decl_of(f).family);
        std::set<std::pair<std::size_t, std::size_t>> clash;
        for (const auto& [cls, families] : of_class) {
            std::map<std::string, std::vector<std::pair<std::size_t, std::size_t>>> by_name;
            for (const auto& family : families)
                if (const auto named = family_names_.find(family); named != family_names_.end()) by_name[named->second].push_back(family);
            for (const auto& [name, all] : by_name)
                if (all.size() > 1) clash.insert(all.begin(), all.end());
        }
        for (const auto& family : clash) family_names_.erase(family);
    }
    for (Fn& f : fns_) {
        const std::string rva = std::format("{:06x}", static_cast<std::uint64_t>(f.va) - base_);
        switch (f.role) {
            case Role::Virtual: f.member = member_name(decl_of(f).family); break;
            case Role::Ctor: f.member = classes_[f.cls].leaf; break;
            case Role::Init: f.member = "ctor_" + rva; break;
            case Role::Dtor: f.member = "~" + classes_[f.cls].leaf; break;
            case Role::Method: f.member = f.name; break;
            default: break;
        }
    }
    {   // (two constructors of a class that take the same parameters cannot both be its constructors: the second takes one of its numbers unsigned -- MFC's
        // CDialog(name, parent) and CDialog(number, parent) -- or, where it has no number it only reads, is a method that does what it did)
        std::map<std::size_t, std::vector<std::pair<const ir::MethodDecl*, Fn*>>> seen;
        const auto same = [](const ir::MethodDecl& a, const ir::MethodDecl& b) {
            if (a.params.size() != b.params.size()) return false;
            for (std::size_t p = 1; p < a.params.size(); ++p) {   // (the first is the object)
                const auto* x = ir::get<ir::Param>(a.params[p]);
                const auto* y = ir::get<ir::Param>(b.params[p]);
                if (x == nullptr || y == nullptr || !x->type || !y->type || !(*x->type == *y->type)) return false;
            }
            return true;
        };
        for (Fn& f : fns_) {
            if (f.role != Role::Ctor) continue;
            const auto* m = ir::get<ir::MethodDecl>(f.tree);
            if (m == nullptr) continue;
            auto& mine = seen[f.cls];
            const auto clash = [&] { return std::ranges::find_if(mine, [&](const auto& o) { return same(*o.first, *m); }); };
            for (std::size_t p = 1; p < m->params.size() && clash() != mine.end(); ++p) {
                Fn* other = clash()->second;
                if (takes_unsigned(f, p)) f.told_apart = other->told_apart = true;
            }
            if (clash() != mine.end()) {
                f.role = Role::Init;
                if (!f.synthetic) f.idiomatic = false;   // (called by that name: as a constructor, the other would be the one called)
                f.member = std::format("ctor_{:06x}", static_cast<std::uint64_t>(f.va) - base_);
            } else {
                mine.emplace_back(m, &f);
            }
        }
    }
    for (const Fn& f : fns_)
        if (f.role == Role::Ctor) classes_[f.cls].has_ctor = true;
    adopt_methods();
}

// The function's parameter `at`, a signed number it only reads, taken as the unsigned one (and read as the signed one it was). False: it is something else.
bool Recoverer::takes_unsigned(Fn& f, std::size_t at) {
    const auto* p = ir::get<ir::Param>(ir::get<ir::MethodDecl>(f.tree)->params[at]);
    return p != nullptr && is_signed_word(p->type) && takes_as(f, at, ir::class_type("uint4"));
}

// The function's parameter `at`, which it only reads, declared as `whole` and read as what it was. False: the function writes it or takes its address.
bool Recoverer::takes_as(Fn& f, std::size_t at, const TypeP& whole) {
    auto* m = ir::get<ir::MethodDecl>(f.tree);
    auto* p = ir::get<ir::Param>(m->params[at]);
    if (p == nullptr || !p->sym || !p->type) return false;
    const TypeP number = p->type;
    const std::string name = p->sym->name;
    for (const Node* n : ir::walk(f.tree)) {
        if (const auto* a = ir::get<ir::Assign>(n); a != nullptr && is_name(a->target, name)) return false;
        if (const auto* u = ir::get<ir::Unary>(n); u != nullptr && (u->op == "&" || u->op == "++" || u->op == "--") && is_name(u->x, name)) return false;
    }
    const std::function<void(Node*&)> read = [&](Node*& n) {
        if (n == nullptr) return;
        if (const auto* nm = ir::get<ir::Name>(n); nm != nullptr && nm->sym && nm->sym->name == name) {
            n = mk_.cast(mk_.name(nm->sym, whole), number);
            return;
        }
        ir::visit(*n, [&](auto& k) { k.each_child([&](Node*& child) { read(child); }); });
    };
    for (Node*& s : body_list(*m)) read(s);
    p->type = whole;
    p->sym->type = whole;
    return true;
}

// The methods no table holds (32-bit: the object comes in ECX). A class's functions hand their own object on to them: such a function is a method of the
// class, or of the base all of the classes that do so have in common.
void Recoverer::adopt_methods() {
    if (pointer_ != 4) return;
    const auto bare = [](const Node* x) {
        x = strip(x);
        while (const auto* cs = ir::get<ir::Cast>(x)) x = strip(cs->x);
        return x;
    };
    const auto object_of = [](const Fn& f) -> std::string {   // (the parameter that is the object, by the engine's name for the one in ECX)
        const auto* m = ir::get<ir::MethodDecl>(f.tree);
        const auto* p = m != nullptr && !m->params.empty() ? ir::get<ir::Param>(m->params[0]) : nullptr;
        const auto* q = m != nullptr && m->params.size() > 1 ? ir::get<ir::Param>(m->params[1]) : nullptr;
        if (q != nullptr && q->sym && q->sym->name == "second") return {};   // (two registers: a __fastcall function, not a method)
        return p != nullptr && p->sym && (p->sym->name == "this" || p->sym->name == "self") ? p->sym->name : std::string();
    };
    const auto common = [&](std::size_t a, std::size_t b) -> std::optional<std::size_t> {
        for (std::optional<std::size_t> x = a; x; x = classes_[*x].base)
            for (std::optional<std::size_t> y = b; y; y = classes_[*y].base)
                if (*x == *y) return x;
        return std::nullopt;
    };
    std::set<Va> not_one;
    for (const Fn& f : fns_)
        if (f.role != Role::Free || f.printf || f.open_list || f.synthetic || !f.thunk_to.empty() || !f.stores.empty() || object_of(f).empty()) not_one.insert(f.va);
    // (one whose address is taken is called by who knows whom: a plain function)
    struct Handed {
        std::size_t by = 0;   // the function that calls, by its place in fns_
        Va to = 0;
    };
    std::vector<Handed> handed;
    for (std::size_t i = 0; i < fns_.size(); ++i) {
        const Fn& f = fns_[i];
        const std::string own = object_of(f);
        std::set<const Node*> called;
        for (const Node* n : ir::walk(f.tree))
            if (const auto* c = ir::get<ir::Call>(n); c != nullptr && c->target != nullptr) {
                called.insert(strip(c->target));
                const auto to = callee(c->target);
                if (to && !own.empty() && !c->args.empty() && is_name(bare(c->args[0]), own)) handed.push_back({i, *to});
            }
        for (const Node* n : ir::walk(f.tree))
            if (ir::is<ir::Name>(n) && !called.contains(n))
                if (const auto to = callee(n)) not_one.insert(*to);
    }
    // (the destructors the compiler made only hand the object on to a base's: local_objects() knows them)
    std::map<Va, Node*> without_record;   // (one with exception handling, without the statements that keep its record: what it does)
    for (const Fn& f : fns_) {
        if (not_one.contains(f.va)) continue;
        const auto record = [](const Node* n) { const auto* nm = ir::get<ir::Name>(n); return nm != nullptr && nm->sym && nm->sym->name.starts_with("unaff_FS_OFFSET"); };
        if (std::ranges::none_of(ir::walk(f.tree), record)) continue;
        Node* copy = ir::clone(*in_.arena, f.tree);
        strip_seh(copy);
        without_record[f.va] = copy;
    }
    for (bool grew = true; grew;) {
        grew = false;
        for (const Fn& f : fns_) {
            if (not_one.contains(f.va)) continue;
            std::size_t calls = 0, others = 0;
            const auto copy = without_record.find(f.va);
            for (const Node* st : ir::statements(ir::get<ir::MethodDecl>(copy != without_record.end() ? copy->second : f.tree)->body)) {
                if (const auto* gone = ir::get<ir::ExprStmt>(st); gone != nullptr && (gone->expr == nullptr || ir::is<ir::Empty>(gone->expr))) continue;
                if (ir::is<ir::Empty>(st) || ir::is<ir::Local>(st) || ir::is<ir::Return>(st) || ir::is<ir::Comment>(st)) continue;
                const auto* e = ir::get<ir::ExprStmt>(st);
                const auto* c = e != nullptr ? ir::get<ir::Call>(bare(e->expr)) : nullptr;
                const auto to = c != nullptr && c->args.size() == 1 ? callee(c->target) : std::nullopt;
                const auto it = to ? fn_at_.find(*to) : fn_at_.end();
                if (c != nullptr && c->sym && c->sym->name.starts_with("~") && c->target != nullptr && is_name(bare(c->target), object_of(f))) ++calls;   // (written as one already)
                else if (it != fn_at_.end() && (fns_[it->second].role == Role::Dtor || (fns_[it->second].role == Role::Free && not_one.contains(*to) && !object_of(fns_[it->second]).empty()))) ++calls;
                else ++others;
            }
            if (calls == 1 && others == 0) not_one.insert(f.va), grew = true;
        }
    }
    // (nor one that ends its own object: a destructor of a class no table tells of)
    std::set<Va> ends;
    for (bool grew = true; grew;) {
        grew = false;
        for (const Handed& h : handed) {
            const Fn& by = fns_[h.by];
            const auto to = fn_at_.find(h.to);
            if (by.role != Role::Free || ends.contains(by.va) || to == fn_at_.end() || ir::get<ir::MethodDecl>(by.tree)->params.size() != 1) continue;
            if (fns_[to->second].role == Role::Dtor || ends.contains(h.to)) ends.insert(by.va), grew = true;
        }
    }
    const auto writable = [](const Fn& f) {   // (a loop whose step or test is statements is written in C)
        for (const Node* n : ir::walk(f.tree))
            if (const auto* loop = ir::get<ir::For>(n)) {
                std::vector<Node*> parts = loop->update;
                if (loop->cond != nullptr) parts.push_back(loop->cond);
                for (Node* part : parts)
                    for (const Node* x : ir::walk(part))
                        if (ir::is<ir::Block>(x)) return false;
            }
        return true;
    };
    std::set<Va> candidates;
    for (const Fn& f : fns_)
        if (!not_one.contains(f.va) && !ends.contains(f.va) && (f.name.starts_with("sub_") || f.name.find("__vf_") != std::string::npos) && writable(f)) candidates.insert(f.va);
    std::size_t adopted = 0;
    for (std::size_t round = 0; round < 64; ++round) {
        std::map<Va, std::optional<std::size_t>> of;
        for (const Handed& h : handed) {
            const Fn& by = fns_[h.by];
            if (not_one.contains(h.to) || by.secondary || by.this_cls || by.role == Role::Free || by.role == Role::Wrapper || by.role == Role::Thunk) continue;
            const auto [at, first] = of.try_emplace(h.to, by.cls);
            if (!first && at->second) at->second = common(*at->second, by.cls);
        }
        bool changed = false;
        for (const auto& [va, cls] : of) {
            const auto it = fn_at_.find(va);
            if (it == fn_at_.end()) continue;
            Fn& f = fns_[it->second];
            if (!cls) {   // (classes with nothing in common hand their objects to it)
                not_one.insert(va);
                changed = changed || f.role == Role::Method;
                f.role = Role::Free;
            } else if (f.role != Role::Method || f.cls != *cls) {
                f.role = Role::Method;
                f.cls = *cls;
                f.member = f.name;
                changed = true;
            }
        }
        if (!changed) break;
    }
    for (const Fn& f : fns_)
        if (f.role == Role::Method) ++adopted;
    if (env::get("CB_CPP_L2_TRACE").has_value()) std::fprintf(stderr, "cpp_l2: %zu functions are methods of the class whose functions hand them their object\n", adopted);
    plain_classes(candidates);
    find_starts();
    constructors_of_static_objects();
    constructors_of_frame_objects();
}

// The methods whose class no table tells of: the functions called on one and the same object are methods of one class, which has no name but the address of
// its first method (`Class_0084A0`).
void Recoverer::plain_classes(const std::set<Va>& candidates) {
    if (classes_.empty()) return;   // (a program of functions, whose objects are the library's)
    const auto bare = [](const Node* x) {
        x = strip(x);
        while (const auto* cs = ir::get<ir::Cast>(x)) x = strip(cs->x);
        return x;
    };
    std::map<Va, Va> group;   // a function -> another of its class (itself: the class's first)
    for (const Va va : candidates)
        if (fns_[fn_at_.at(va)].role == Role::Free) group[va] = va;
    const auto first = [&](Va va) {
        while (group.at(va) != va) va = group.at(va);
        return va;
    };
    const auto join = [&](Va a, Va b) {
        a = first(a);
        b = first(b);
        group[std::max(a, b)] = std::min(a, b);
    };
    for (const Fn& f : fns_) {
        std::map<std::string, std::size_t> given;   // (a variable given a second value may be a second object)
        std::map<std::string, Va> on;
        for (const Node* n : ir::walk(f.tree)) {
            if (const auto* a = ir::get<ir::Assign>(n))
                if (const auto* nm = ir::get<ir::Name>(bare(a->target)); nm != nullptr && nm->sym) ++given[nm->sym->name];
            if (const auto* l = ir::get<ir::Local>(n); l != nullptr && l->sym && l->init != nullptr) ++given[l->sym->name];
        }
        const auto* m = ir::get<ir::MethodDecl>(f.tree);
        if (group.contains(f.va) && m != nullptr && !m->params.empty())
            if (const auto* p = ir::get<ir::Param>(m->params[0]); p != nullptr && p->sym && given[p->sym->name] == 0) on[p->sym->name] = f.va;
        for (const Node* n : ir::walk(f.tree)) {
            const auto* c = ir::get<ir::Call>(n);
            if (c == nullptr || c->target == nullptr || c->args.empty()) continue;
            const auto to = callee(c->target);
            if (!to || !group.contains(*to)) continue;
            const Node* object = bare(c->args[0]);
            const auto* at = ir::get<ir::Unary>(object);
            const auto* nm = ir::get<ir::Name>(at != nullptr && at->op == "&" ? bare(at->x) : object);
            if (nm == nullptr || !nm->sym || (at == nullptr && given[nm->sym->name] > 1)) continue;
            const auto [seen, fresh] = on.try_emplace((at != nullptr ? "&" : "") + nm->sym->name, *to);
            if (!fresh) join(seen->second, *to);
        }
    }
    std::map<Va, std::size_t> made;
    std::size_t methods = 0;
    std::map<std::size_t, std::size_t> sizes;
    for (const auto& [va, next] : group) {
        const Va of = first(va);
        const auto [at, fresh] = made.try_emplace(of, classes_.size());
        if (fresh) {
            Cls k;
            k.leaf = k.cpp = k.name = std::format("Class_{:06X}", static_cast<std::uint64_t>(of) - base_);
            k.decorated = "." + k.name;
            k.plain = true;
            classes_.push_back(std::move(k));
        }
        Fn& f = fns_[fn_at_.at(va)];
        f.role = Role::Method;
        f.cls = at->second;
        f.member = f.name;
        ++methods;
        ++sizes[f.cls];
    }
    std::size_t biggest = 0;
    for (const auto& [cls, n] : sizes) biggest = std::max(biggest, n);
    if (env::get("CB_CPP_L2_TRACE").has_value()) std::fprintf(stderr, "cpp_l2: %zu methods of %zu classes without a table, the biggest of %zu\n", methods, made.size(), biggest);
}

namespace {

// The type a decompiled parameter or result takes in a virtual function's family: a floating-point one stays so; others are `uint8`
// (a register's whole width; `int` in a 32-bit program, where nothing seen is wider) unless every implementation agrees.
TypeP family_type(const std::vector<TypeP>& seen, std::int64_t pointer) {
    TypeP first;
    bool same = true, wide = pointer != 4;
    for (const TypeP& t : seen) {
        if (!t) continue;
        if (is_float(t)) return t;
        if (!ptr_of(t) && scalar_bytes(t) > 4) wide = true;
        if (!first) first = t;
        else if (!(*first == *t)) same = false;
    }
    return first && same ? first : ir::class_type(wide ? "uint8" : "int4");
}

}  // namespace

// A value the program kept in a register between two statements is no variable of the source: `v = f(); return v;` is `return f();`, `v = f(); if (v == 0)`
// is `if (f() == 0)`, and `v = f();` that nobody reads is `f();`. (A variable of the frame, `iStack_8`, is one and stays.)
// One function's. (Functions of its own, not lambdas in one another: the compiler ran out of stack on those.)
struct Recoverer::ValueFolder {
    // what becomes of a variable from a statement on: read (or not known), set anew or the function left, or neither by the list's end
    enum class Next { Read, Gone, Falls };
    struct Above {
        const std::vector<Node*>* list;
        std::size_t at;
        bool again;   // (a loop or a switch: what follows is not only what is written after)
    };
    struct Look {   // looking for the one place v is read in an expression
        const std::string& v;
        const Node* root;
        bool e_acts;
        Node** found = nullptr;
        bool ok = true;
    };

    ValueFolder(Recoverer& r, Fn& f) : r_(r), fn_(f), tree_(f.tree) {}
    std::size_t run();

    static Node*& bare(Node*& at);
    static const Node* under(const Node* n) {   // (without its casts)
        n = strip(n);
        while (const auto* cs = ir::get<ir::Cast>(n)) n = strip(cs->x);
        return n;
    }
    static bool acts(Node* n);
    void find_temps();
    void count();
    std::string temp_of(const Node* n) const;
    std::string stored(Node* st, Node**& value) const;
    bool prints(Node* n) const;
    bool written_otherwise(Node* n) const;
    bool look(Node*& n, bool stored_to, Look& at) const;
    Node** place(Node*& root, const std::string& v, bool e_acts) const;
    std::size_t times_in(Node* n, const std::string& v) const;
    Next next_of(const std::vector<Node*>& list, std::size_t from, const std::string& v) const;
    bool dead_from(const std::vector<Node*>& list, std::size_t from, const std::string& v) const;
    bool ends_with(const std::vector<Node*>& list, const std::string& v) const;
    void returns_after(std::vector<Node*>& list, const ir::Return& r) const;
    void scan(std::vector<Node*>& list);
    void scan(ir::Suite& suite);
    void scan_inside(Node* st);
    void move_returns(std::vector<Node*>& list);
    void move_calls(std::vector<Node*>& list);
    Node** read_at(std::vector<Node*>& list, std::size_t j, const std::string& v, bool e_acts) const;
    void fold(std::vector<Node*>& list, std::size_t j);
    bool called_first(const ir::Call& made, Node* user, const std::string& v) const;
    bool read_only_by(const ir::If& i, const std::vector<Node*>& list, std::size_t j, const std::string& v) const;

    Recoverer& r_;
    const Fn& fn_;
    Node* tree_;
    std::map<std::string, TypeP> temps;   // the registers' variables, whose address nobody takes
    std::map<std::string, std::size_t> uses;
    std::vector<Above> above;
    std::size_t made = 0;
    bool changed = false;
};

Node*& Recoverer::ValueFolder::bare(Node*& at) {
    Node** p = &at;
    while (*p != nullptr && ir::is<ir::Cast>(*p)) p = &ir::get<ir::Cast>(*p)->x;
    return *p;
}

void Recoverer::ValueFolder::find_temps() {
    for (const Node* n : ir::walk(tree_))
        if (const auto* l = ir::get<ir::Local>(n); l != nullptr && l->sym && (l->init == nullptr || (l->sym->name == "self" && ir::is<ir::This>(under(l->init)))) && l->sym->name.find("Stack") == std::string::npos && (!l->sym->name.starts_with("in_") || l->sym->name == "in_EAX") &&
            (ptr_of(l->type) != nullptr || scalar_bytes(l->type) > 0))
            if (!temps.emplace(l->sym->name, l->type).second) temps[l->sym->name] = TypeP();   // (two of one name)
    // (the object's register, used again for something else once the object is not needed any more)
    const auto* m = ir::get<ir::MethodDecl>(tree_);
    if (const auto* p = m->params.empty() ? nullptr : ir::get<ir::Param>(m->params[0]); p != nullptr && p->sym && (p->sym->name == "this" || p->sym->name == "self") && p->type)
        if (std::ranges::any_of(ir::walk(tree_), [&](const Node* n) {
                const auto* a = ir::get<ir::Assign>(n);
                return a != nullptr && (ir::is<ir::This>(under(a->target)) || is_name(under(a->target), p->sym->name));
            })) {
            for (Node* n : ir::walk(tree_))
                if (ir::is<ir::This>(n)) n->kind = ir::Name{p->sym};   // (a variable like any other then)
            temps.emplace(p->sym->name, p->type);
        }
    for (Node* n : ir::walk(tree_))
        if (auto* u = ir::get<ir::Unary>(n); u != nullptr && (u->op == "&" || u->op == "++" || u->op == "--") && u->x != nullptr)
            if (const auto* nm = ir::get<ir::Name>(bare(u->x)); nm != nullptr && nm->sym) temps.erase(nm->sym->name);
    std::erase_if(temps, [](const auto& t) { return !t.second; });
}

void Recoverer::ValueFolder::count() {
    uses.clear();
    for (const Node* n : ir::walk(tree_))
        if (const auto* nm = ir::get<ir::Name>(n); nm != nullptr && nm->sym) ++uses[nm->sym->name];
}

std::string Recoverer::ValueFolder::temp_of(const Node* n) const {
    const auto* nm = ir::get<ir::Name>(n);
    return nm != nullptr && nm->sym && temps.contains(nm->sym->name) ? nm->sym->name : std::string();
}

// `v = E;`: v
std::string Recoverer::ValueFolder::stored(Node* st, Node**& value) const {
    auto* e = ir::get<ir::ExprStmt>(st);
    auto* a = e != nullptr && e->expr != nullptr ? ir::get<ir::Assign>(e->expr) : nullptr;
    if (a == nullptr || a->op || a->value == nullptr) return std::string();
    value = &a->value;
    return temp_of(a->target);
}

// (a call of printf: it takes the pushes an earlier call was given too many)
bool Recoverer::ValueFolder::prints(Node* n) const {
    for (const Node* x : ir::walk(n))
        if (const auto* c = ir::get<ir::Call>(x); c != nullptr && c->target != nullptr)
            if (const auto to = r_.callee(c->target))
                if (const auto it = r_.fn_at_.find(*to); it != r_.fn_at_.end() && r_.fns_[it->second].printf) return true;
    return false;
}

// (a call C++ writes as something else -- delete, a destructor, a constructor, throw, dynamic_cast, the cookie's check -- is known by its own statement)
bool Recoverer::ValueFolder::written_otherwise(Node* n) const {
    for (const Node* x : ir::walk(n)) {
        const auto* c = ir::get<ir::Call>(x);
        if (c == nullptr || c->target == nullptr) continue;
        std::string name;
        if (const auto* nm = ir::get<ir::Name>(strip(c->target)); nm != nullptr && nm->sym) name = nm->sym->name;
        if (const auto to = r_.callee(c->target)) {
            if (const auto known_as = r_.in_.names->find(*to); known_as != r_.in_.names->end()) name += " " + known_as->second;
            if (const auto it = r_.fn_at_.find(*to); it != r_.fn_at_.end()) {
                const Fn& g = r_.fns_[it->second];
                const bool to_an_import = g.role == Role::Thunk && !g.thunk_to.empty();   // (`jmp [EndPage]`)
                if (g.role != Role::Free && g.role != Role::Method && g.role != Role::Virtual && !to_an_import) return true;
                name += " " + g.name + " " + g.thunk_to;
            }
        }
        for (const char* w : {"??3@", "__3_", "??_V", "__V_", "delete", "free", "Throw", "RTDynamicCast", "security_check_cookie", "swi"})
            if (name.find(w) != std::string::npos) return true;
    }
    return false;
}

bool Recoverer::ValueFolder::acts(Node* n) {
    for (const Node* x : ir::walk(n)) {
        if (ir::is<ir::Call>(x) || ir::is<ir::New>(x) || ir::is<ir::Assign>(x)) return true;
        if (const auto* u = ir::get<ir::Unary>(x); u != nullptr && (u->op == "++" || u->op == "--" || u->op == "delete" || u->op == "delete[]")) return true;
    }
    return false;
}

// (true: v is in it)
bool Recoverer::ValueFolder::look(Node*& n, bool stored_to, Look& at) const {
    if (n == nullptr) return false;
    if (temp_of(n) == at.v) return at.found = &n, true;
    bool inside = false;
    int k = 0;
    const auto* given = ir::get<ir::Call>(n);
    const auto* b = ir::get<ir::Binary>(n);
    const bool maybe = (b != nullptr && (b->op == "&&" || b->op == "||" || b->op == "??")) || ir::is<ir::Cond>(n);
    const auto* as = ir::get<ir::Assign>(n);
    if (as != nullptr && as->op) at.ok = at.ok && !at.e_acts;
    Node* target = as != nullptr ? as->target : nullptr;
    ir::visit(*n, [&](auto& x) {
        x.each_child([&](Node*& child) {
            const bool ok = at.ok;
            const bool in = look(child, child == target, at);
            if (in && maybe && k > 0) at.ok = false;
            // (Visual C++ 4 pushes the last argument first, and loads the object and the function after them: an argument before v's, and what is called, come
            // later. Of `v + [place]` it reads the place last.)
            if (r_.of_the_time_ && !in) {
                if (given != nullptr && !inside) at.ok = ok;
                else if (b != nullptr && inside && !maybe && !acts(child)) at.ok = ok;
            }
            inside = inside || in;
            ++k;
        });
    });
    if (!inside) {
        if (ir::is<ir::Call>(n) || ir::is<ir::New>(n) || ir::is<ir::Assign>(n)) at.ok = false;
        const auto* u = ir::get<ir::Unary>(n);
        if (u != nullptr && (u->op == "++" || u->op == "--" || u->op.starts_with("delete"))) at.ok = false;
        if (at.e_acts && !stored_to && (ir::is<ir::Select>(n) || ir::is<ir::Index>(n) || (u != nullptr && u->op == "*"))) at.ok = false;
        if (const auto* nm = ir::get<ir::Name>(n); at.e_acts && nm != nullptr && nm->sym && nm->sym->kind != ir::SymKind::Param && !temps.contains(nm->sym->name) && !r_.callee(n)) at.ok = false;
    } else if (n == at.root && as == nullptr && ir::is<ir::Unary>(n) && ir::get<ir::Unary>(n)->op == "&") {
        at.ok = false;
    }
    return inside;
}

// where v is read in an expression, if nothing else of it can tell whether E is worked out there or just before it
Node** Recoverer::ValueFolder::place(Node*& root, const std::string& v, bool e_acts) const {
    Look at{v, root, e_acts};
    const bool in = look(root, false, at);
    return in && at.ok ? at.found : nullptr;
}

std::size_t Recoverer::ValueFolder::times_in(Node* n, const std::string& v) const {
    std::size_t k = 0;
    for (const Node* x : ir::walk(n))
        if (temp_of(x) == v) ++k;
    return k;
}

Recoverer::ValueFolder::Next Recoverer::ValueFolder::next_of(const std::vector<Node*>& list, std::size_t from, const std::string& v) const {
    for (std::size_t k = from; k < list.size(); ++k) {
        Node* st = list[k];
        bool jumps = false;
        for (const Node* x : ir::walk(st)) jumps = jumps || ir::is<ir::Goto>(x) || ir::is<ir::Break>(x) || ir::is<ir::Continue>(x) || ir::is<ir::Try>(x) || ir::is<ir::Labeled>(x);
        if (jumps) return Next::Read;
        if (ir::is<ir::Return>(st)) return times_in(st, v) > 0 ? Next::Read : Next::Gone;
        if (auto* i = ir::get<ir::If>(st)) {
            if (times_in(i->cond, v) > 0) return Next::Read;
            const Next a = next_of(ir::statements(i->then), 0, v), b = next_of(ir::statements(i->orelse), 0, v);
            if (a == Next::Read || b == Next::Read) return Next::Read;
            if (a == Next::Gone && b == Next::Gone) return Next::Gone;
            continue;
        }
        if (auto* b = ir::get<ir::Block>(st)) {
            const Next a = next_of(b->stmts, 0, v);
            if (a != Next::Falls) return a;
            continue;
        }
        if (times_in(st, v) == 0) continue;
        Node** value = nullptr;
        return stored(st, value) == v && times_in(*value, v) == 0 ? Next::Gone : Next::Read;
    }
    return Next::Falls;
}

bool Recoverer::ValueFolder::dead_from(const std::vector<Node*>& list, std::size_t from, const std::string& v) const {
    Next n = next_of(list, from, v);
    for (std::size_t k = above.size(); n == Next::Falls && k-- > 0;) {
        if (above[k].again) return false;
        n = next_of(*above[k].list, above[k].at + 1, v);
    }
    return n != Next::Read;
}

// (the last thing each way does is to set v, or to leave)
bool Recoverer::ValueFolder::ends_with(const std::vector<Node*>& list, const std::string& v) const {
    if (list.empty()) return false;
    Node* last = list.back();
    if (ir::is<ir::Return>(last) || ir::is<ir::Goto>(last)) return true;
    Node** value = nullptr;
    if (stored(last, value) == v) return true;
    if (const auto* b = ir::get<ir::Block>(last)) return ends_with(b->stmts, v);
    if (const auto* i = ir::get<ir::If>(last)) return ends_with(ir::statements(i->then), v) && ends_with(ir::statements(i->orelse), v);
    return false;
}

void Recoverer::ValueFolder::returns_after(std::vector<Node*>& list, const ir::Return& r) const {
    Node* last = list.back();
    if (ir::is<ir::Return>(last) || ir::is<ir::Goto>(last)) return;
    if (auto* b = ir::get<ir::Block>(last)) return returns_after(b->stmts, r);
    if (auto* i = ir::get<ir::If>(last)) {
        for (ir::Suite* suite : {&i->then, &i->orelse}) {
            std::vector<Node*> inner = ir::statements(*suite);
            returns_after(inner, r);
            *suite = std::move(inner);
        }
        return;
    }
    Node* from = r.expr;
    while (const auto* cs = ir::get<ir::Cast>(from)) from = cs->x;
    list.push_back(r_.mk_.make(ir::Return{r_.mk_.make(ir::Name{ir::get<ir::Name>(from)->sym}, from->type)}));
}

// a return after the ways that set what it gives back is one at the end of each
void Recoverer::ValueFolder::move_returns(std::vector<Node*>& list) {
    for (std::size_t j = 0; j + 1 < list.size(); ++j) {
        const auto* i = ir::get<ir::If>(list[j]);
        auto* r = ir::get<ir::Return>(list[j + 1]);
        if (i == nullptr || r == nullptr || r->expr == nullptr) continue;
        const std::string v = temp_of(bare(r->expr));
        if (v.empty() || !ends_with({list[j]}, v)) continue;
        std::vector<Node*> one{list[j]};
        returns_after(one, *r);
        list.erase(list.begin() + static_cast<std::ptrdiff_t>(j) + 1);
        count();
        changed = true;
    }
}

// `if (c) { v = 1000; } else { v = 1001; } f(v);` had the call in each way: `f(c ? 1000 : 1001)` has no jump in optimised code, and the compiler joins
// what is the same at the end of two ways.
void Recoverer::ValueFolder::move_calls(std::vector<Node*>& list) {
    if (!r_.of_the_time_) return;
    for (std::size_t j = 0; j + 1 < list.size(); ++j) {
        auto* i = ir::get<ir::If>(list[j]);
        auto* user = ir::get<ir::ExprStmt>(list[j + 1]);
        auto* call = user != nullptr && user->expr != nullptr ? ir::get<ir::Call>(bare(user->expr)) : nullptr;
        if (i == nullptr || call == nullptr) continue;
        std::string v;
        std::vector<Node*> ways[2] = {ir::statements(i->then), ir::statements(i->orelse)};
        std::vector<Node*>* ends[2] = {nullptr, nullptr};
        bool right = true;
        for (int k = 0; k < 2 && right; ++k) {
            std::vector<Node*>* at = &ways[k];
            while (!at->empty() && ir::is<ir::Block>(at->back())) at = &ir::get<ir::Block>(at->back())->stmts;
            Node** value = nullptr;
            const std::string set = at->empty() ? std::string() : stored(at->back(), value);
            right = !set.empty() && (k == 0 || set == v) && ir::is<ir::Lit>(bare(*value));
            if (k == 0) v = set;
            ends[k] = at;
        }
        if (!right || times_in(list[j + 1], v) != 1 || !dead_from(list, j + 2, v)) continue;
        if (std::ranges::none_of(call->args, [&](Node* a) { return temp_of(bare(a)) == v; })) continue;
        for (std::vector<Node*>* at : ends) {
            Node** value = nullptr;
            stored(at->back(), value);
            Node* own = ir::clone(*r_.in_.arena, list[j + 1]);
            for (Node* n : ir::walk(own))
                if (auto* c = ir::get<ir::Call>(n))
                    for (Node*& a : c->args)
                        if (temp_of(bare(a)) == v) a = r_.mk_.cast(*value, temps.at(v));
            at->back() = own;
        }
        i->then = std::move(ways[0]);
        i->orelse = std::move(ways[1]);
        list.erase(list.begin() + static_cast<std::ptrdiff_t>(j) + 1);
        count();
        changed = true;
    }
}

void Recoverer::ValueFolder::scan(ir::Suite& suite) {
    std::vector<Node*> inner = ir::statements(suite);
    scan(inner);
    suite = std::move(inner);
}

void Recoverer::ValueFolder::scan_inside(Node* st) {
    if (auto* i = ir::get<ir::If>(st)) scan(i->then), scan(i->orelse);
    if (auto* b = ir::get<ir::Block>(st)) scan(b->stmts);
    if (auto* w = ir::get<ir::While>(st)) scan(w->body);
    if (auto* d = ir::get<ir::DoWhile>(st)) scan(d->body);
    if (auto* fr = ir::get<ir::For>(st)) scan(fr->body);
    if (auto* sw = ir::get<ir::Switch>(st))
        for (Node* c : sw->cases)
            if (auto* cs = ir::get<ir::Case>(c)) scan(cs->body);
}

void Recoverer::ValueFolder::scan(std::vector<Node*>& list) {
    move_returns(list);
    move_calls(list);
    for (std::size_t k = 0; k < list.size(); ++k) {
        above.push_back({&list, k, !ir::is<ir::If>(list[k]) && !ir::is<ir::Block>(list[k])});
        scan_inside(list[k]);
        above.pop_back();
    }
    for (std::size_t j = list.size(); j-- > 0;) fold(list, j);
}

// where the statement after `v = E;` reads v, if E can be written there
Node** Recoverer::ValueFolder::read_at(std::vector<Node*>& list, std::size_t j, const std::string& v, bool e_acts) const {
    Node* next = list[j + 1];
    auto* r = ir::get<ir::Return>(next);
    if (r != nullptr && r->expr != nullptr && temp_of(bare(r->expr)) == v) return &bare(r->expr);
    Node** head = nullptr;
    bool anew = false;
    if (r != nullptr) head = &r->expr;
    else if (auto* i = ir::get<ir::If>(next)) head = &i->cond;
    else if (auto* sw = ir::get<ir::Switch>(next)) head = &sw->expr;
    else if (auto* e = ir::get<ir::ExprStmt>(next)) {
        head = &e->expr;
        if (Node** after = nullptr; stored(next, after) == v) head = after, anew = true;   // (`v = v & 0xffff`)
    }
    if (head == nullptr || *head == nullptr || times_in(*head, v) != 1) return nullptr;
    if (uses.at(v) != 2 && !anew) {
        if (const auto* i = ir::get<ir::If>(next)) {
            if (!read_only_by(*i, list, j, v)) return nullptr;
        } else if (ir::is<ir::Switch>(next)) {
            return nullptr;
        } else if (r == nullptr && !dead_from(list, j + 2, v)) {
            return nullptr;
        }
    }
    return e_acts && prints(*head) ? nullptr : place(*head, v, e_acts);
}

// `v = g(); f(a, v)` is not `f(a, g())`: a is pushed after the call of g, which the function's own pushes between the two calls tell.
bool Recoverer::ValueFolder::called_first(const ir::Call& made_by, Node* user, const std::string& v) const {
    const auto called = r_.called_by(made_by);
    const auto pushed = called ? fn_.pushed_after.find(*called) : fn_.pushed_after.end();
    if (pushed == fn_.pushed_after.end()) return false;
    const ir::Call* inner = nullptr;   // (the innermost call v is given to, or is the object of)
    std::size_t least = 0, before = 0;
    for (Node* n : ir::walk(user)) {
        const auto* c = ir::get<ir::Call>(n);
        if (c == nullptr || times_in(n, v) == 0) continue;
        const std::size_t size = ir::walk(n).size();
        if (inner != nullptr && size >= least) continue;
        inner = c;
        least = size;
        before = 0;   // (the values pushed after v is there when it is worked out in its place: itself and the arguments before it)
        for (std::size_t i = 0; i < c->args.size(); ++i)
            if (times_in(c->args[i], v) != 0) before = i + 1;
    }
    return inner != nullptr && before != inner->args.size() && pushed->second == inner->args.size();
}

// Whether the condition of the `if` after list[j] is the last that reads what v has there.
bool Recoverer::ValueFolder::read_only_by(const ir::If& i, const std::vector<Node*>& list, std::size_t j, const std::string& v) const {
    const Next a = next_of(ir::statements(i.then), 0, v), b = next_of(ir::statements(i.orelse), 0, v);
    if (a == Next::Read || b == Next::Read) return false;
    return (a != Next::Falls && b != Next::Falls) || dead_from(list, j + 2, v);
}

void Recoverer::ValueFolder::fold(std::vector<Node*>& list, std::size_t j) {
    Node** value = nullptr;
    const std::string v = stored(list[j], value);
    if (v.empty() || written_otherwise(*value)) return;
    const bool e_acts = acts(*value);
    if (ir::is<ir::Call>(bare(*value)) && (uses[v] == 1 || dead_from(list, j + 1, v))) {   // nobody reads it (what the call itself is given is read before)
        ir::get<ir::ExprStmt>(list[j])->expr = bare(*value);
        --uses[v], ++made, changed = true;
        return;
    }
    if (!e_acts && dead_from(list, j + 1, v)) {   // (what a register was left with)
        list.erase(list.begin() + static_cast<std::ptrdiff_t>(j));
        --uses[v], ++made, changed = true;
        return;
    }
    if (j + 1 >= list.size()) return;
    Node** at = read_at(list, j, v, e_acts);
    if (const Va made_at = last_origin(list[j]);   // `if (f() != g())`: the code shows that the two are in one expression
        at == nullptr && ir::is<ir::Call>(bare(*value)) && std::ranges::any_of(fn_.held, [&](const auto& h) { return made_at >= h.first && made_at <= h.second; }))
        if (auto* i = ir::get<ir::If>(list[j + 1]); i != nullptr && i->cond != nullptr && times_in(i->cond, v) == 1 && read_only_by(*i, list, j, v)) {
            auto* b = ir::get<ir::Binary>(bare(i->cond));
            while (b != nullptr && (b->op == "&&" || b->op == "||")) b = ir::get<ir::Binary>(bare(b->left));
            if (b != nullptr && (b->op == "==" || b->op == "!=" || b->op == "<" || b->op == ">" || b->op == "<=" || b->op == ">=")) {
                if (temp_of(bare(b->left)) == v) at = &bare(b->left);
                else if (temp_of(bare(b->right)) == v) at = &bare(b->right);
            }
        }
    if (at == nullptr) return;
    if (const auto* made_by = ir::get<ir::Call>(bare(*value)); made_by != nullptr && r_.of_the_time_ && called_first(*made_by, list[j + 1], v)) return;
    if (const auto* made_by = ir::get<ir::Call>(bare(*value)); made_by != nullptr && r_.of_the_time_ && !fn_.kept_after.empty())
        if (const auto called = r_.called_by(*made_by); called && fn_.kept_after.contains(*called)) return;
    *at = r_.mk_.cast(*value, temps.at(v));
    uses[v] -= 2;
    list.erase(list.begin() + static_cast<std::ptrdiff_t>(j));
    ++made, changed = true;
}

std::size_t Recoverer::ValueFolder::run() {
    find_temps();
    if (temps.empty()) return 0;
    std::vector<Node*>& body = body_list(*ir::get<ir::MethodDecl>(tree_));
    for (int round = 0; round < 4; ++round) {
        changed = false;
        count();
        scan(body);
        if (!changed) break;
    }
    count();
    std::erase_if(body, [&](const Node* st) { const auto* l = ir::get<ir::Local>(st); return l != nullptr && l->sym && temps.contains(l->sym->name) && uses[l->sym->name] == 0; });
    // `self`, the object in a register of its own, that nothing else is ever put in is the object
    Node* object = nullptr;
    bool set = !temps.contains("self");
    for (Node* st : body)
        if (auto* l = ir::get<ir::Local>(st); l != nullptr && l->sym && l->sym->name == "self" && l->init != nullptr) object = object == nullptr ? st : object, set = set || object != st;
    for (Node* n : ir::walk(tree_))
        if (const auto* a = ir::get<ir::Assign>(n); a != nullptr && a->target != nullptr && temp_of(under(a->target)) == "self") set = true;
    if (object != nullptr && !set) {
        const auto* l = ir::get<ir::Local>(object);
        const TypeP own = under(l->init)->type, as = l->type;
        for (Node* n : ir::walk(tree_))
            if (temp_of(n) == "self") {
                const Node* const written = r_.mk_.cast(r_.mk_.this_node(own), as);
                n->kind = written->kind;
                n->type = written->type;
            }
        std::erase(body, object);
        ++made;
    }
    return made;
}

// A variable of two bytes the decompiler shows as four: only its low half is ever set (`v = v & 0xffff0000`) and read (`(unsigned short)v`).
void Recoverer::narrow_locals(Fn& f) {
    std::map<std::string, ir::Local*> wide;
    for (Node* n : ir::walk(f.tree))
        if (auto* l = ir::get<ir::Local>(n); l != nullptr && l->sym && l->init == nullptr && !ptr_of(l->type) && !is_float(l->type) && scalar_bytes(l->type) == 4)
            if (!wide.emplace(l->sym->name, l).second) wide[l->sym->name] = nullptr;   // (two of one name)
    const auto under = [](const Node* x) {
        x = strip(x);
        while (const auto* cs = ir::get<ir::Cast>(x)) x = strip(cs->x);
        return x;
    };
    const auto masked = [&](const Node* x, const std::string& v, std::int64_t mask) {
        const auto* b = ir::get<ir::Binary>(under(x));
        if (b == nullptr || b->op != "&" || !is_name(under(b->left), v)) return false;
        const auto k = int_of(under(b->right));
        return k && (*k & 0xFFFFFFFF) == mask;
    };
    const TypeP half = ir::class_type("uint2");
    for (const auto& [v, local] : wide) {
        if (local == nullptr) continue;
        std::size_t all = 0, good = 0, kept = 0;
        bool whole = false;   // (all four bytes are set somewhere)
        std::vector<ir::Assign*> sets;
        for (Node* n : ir::walk(f.tree)) {
            if (is_name(n, v)) ++all;
            if (auto* a = ir::get<ir::Assign>(n); a != nullptr && is_name(strip(a->target), v)) {
                const auto* either = ir::get<ir::Binary>(under(a->value));
                const auto number = int_of(under(a->value));
                if (!a->op && masked(a->value, v, 0xFFFF0000)) good += 2, ++kept;
                else if (!a->op && either != nullptr && either->op == "|" && masked(either->left, v, 0xFFFF0000)) good += 2, ++kept;
                else if (!a->op && number && *number >= 0 && *number <= 0xFFFF) ++good;
                else whole = true;
                sets.push_back(a);
            } else if (const auto* cs = ir::get<ir::Cast>(n); cs != nullptr && is_name(strip(cs->x), v) && !ptr_of(n->type) && scalar_bytes(n->type) == 2) {
                ++good;
            } else if (const auto* u = ir::get<ir::Unary>(n); u != nullptr && u->op == "&" && !u->postfix && is_name(strip(u->x), v)) {
                ++good;
            } else if (masked(n, v, 0xFFFF) && ir::is<ir::Binary>(n)) {
                ++good;
            }
        }
        if (whole || kept == 0 || good != all) continue;
        for (ir::Assign* a : sets) {
            if (masked(a->value, v, 0xFFFF0000)) a->value = mk_.lit(0);
            else if (const auto* either = ir::get<ir::Binary>(under(a->value)); either != nullptr && either->op == "|") a->value = mk_.cast(either->right, half);
        }
        local->type = half;
        local->sym->type = half;
        for (Node* n : ir::walk(f.tree))
            if (is_name(n, v)) n->type = half;
    }
}

// A structure the system is handed: its declaration says which, `GetClientRect(HWND, LPRECT)`, and it is one object where the engine has a variable for each
// member. (Only the first member's address is seen to be given away: the writes of the others looked like writes of variables nobody reads.)
std::size_t Recoverer::system_records(Fn& f) {
    if (pointer_ != 4 || in_.knowledge == nullptr) return 0;
    struct Var {
        ir::Local* decl = nullptr;
        std::int64_t at = 0, size = 0;
        TypeP elem;   // (an array's)
        ir::SymP whole;   // once it is part of one
        const windows_records::Record* record = nullptr;
        std::int64_t offset = 0;
    };
    std::map<std::string, Var> vars;
    std::set<std::int64_t> places;
    for (Node* n : ir::walk(f.tree)) {
        auto* l = ir::get<ir::Local>(n);
        const std::size_t k = l != nullptr && l->sym ? l->sym->name.rfind("Stack_") : std::string::npos;
        if (k == std::string::npos || !l->type) continue;
        const auto at = text::parse_int<std::int64_t>(std::string_view(l->sym->name).substr(k + 6), 16);
        if (!at) continue;
        if (!places.insert(*at).second) return 0;   // (one place under two names)
        Var v{l, *at, 0, {}, {}, nullptr, 0};
        if (const auto* a = std::get_if<ir::ArrayType>(&l->type->body)) v.elem = a->elem, v.size = a->count ? static_cast<std::int64_t>(*a->count) * scalar_bytes(a->elem) : 0;
        else v.size = ptr_of(l->type) ? pointer_ : scalar_bytes(l->type);
        vars[l->sym->name] = v;
    }
    if (vars.empty()) return 0;
    const auto bare = [](const Node* x) {
        x = strip(x);
        while (const auto* cs = ir::get<ir::Cast>(x)) x = strip(cs->x);
        return x;
    };
    const auto var_of = [&](const Node* x) -> Var* {
        const auto* nm = ir::get<ir::Name>(x);
        const auto it = nm != nullptr && nm->sym ? vars.find(nm->sym->name) : vars.end();
        return it == vars.end() ? nullptr : &it->second;
    };
    const auto head = in_.image != nullptr ? in_.image->read_rva(static_cast<std::uint64_t>(f.va) - base_, 3) : std::nullopt;
    const std::int64_t top = head && head->size() == 3 && (*head)[0] == 0x55 && (*head)[1] == 0x8B && (*head)[2] == 0xEC ? 4 : 0;   // (push ebp / mov ebp, esp)
    std::size_t made = 0;
    for (const Node* n : ir::walk(f.tree)) {
        const auto* c = ir::get<ir::Call>(n);
        const auto* to = c != nullptr && c->target != nullptr && !c->sym ? ir::get<ir::Name>(bare(c->target)) : nullptr;
        if (to == nullptr || !to->sym || callee(c->target)) continue;
        auto known = declared_.find(to->sym->name);
        if (known == declared_.end()) known = declared_.emplace(to->sym->name, in_.knowledge->declared(to->sym->name)).first;
        if (!known->second || known->second->parameters.size() != c->args.size()) continue;
        for (std::size_t i = 0; i < c->args.size(); ++i) {
            const Node* given = bare(c->args[i]);
            const auto* u = ir::get<ir::Unary>(given);
            Var* first = var_of(u != nullptr && u->op == "&" ? bare(u->x) : given);
            if (first == nullptr || first->record != nullptr || ((u == nullptr || u->op != "&") && !first->elem)) continue;
            const windows_records::Record* r = windows_records::given(to->sym->name, i, known->second->parameters[i].second, [&](std::size_t k) { return k < c->args.size() ? int_of(bare(c->args[k])) : std::nullopt; });
            if (r == nullptr) r = windows_records::given(to->sym->name, i, known->second->parameters[i].first, [&](std::size_t k) { return k < c->args.size() ? int_of(bare(c->args[k])) : std::nullopt; });
            if (r == nullptr) continue;
            const std::int64_t from = first->at, end = first->at - static_cast<std::int64_t>(r->size);   // (a place's number falls as its address grows)
            if (end < top) continue;
            bool whole = true;
            for (const auto& [name, v] : vars) {
                const std::int64_t its_end = v.at - std::max<std::int64_t>(v.size, 1);
                if (v.at <= end || its_end >= from) continue;
                whole = whole && v.at <= from && its_end >= end && v.size != 0 && v.decl->init == nullptr && v.record == nullptr;
            }
            if (!whole) continue;
            TypeP& type = record_types_[r->name];
            if (!type) {
                ir::RecordType t;
                t.name = r->name;
                t.size = r->size;
                for (const windows_records::Field& field : r->fields) t.fields.push_back({field.name, field.offset, ir::class_type(field.size == 4 ? "int4" : "uint" + std::to_string(field.size)), false});
                type = ir::make_type(std::move(t));
            }
            const ir::SymP object = ir::make_sym(ir::SymKind::Local, std::format("{}Stack_{:x}", text::lower(r->name), from), std::nullopt, false, type);
            for (auto& [name, v] : vars)
                if (v.at <= from && v.at > end) v.whole = object, v.record = r, v.offset = from - v.at;
            first->decl->sym = object;
            first->decl->type = type;
            ++made;
        }
    }
    if (made == 0) return 0;
    const TypeP byte_at = ir::pointer_to(ir::class_type("uint1"));
    const auto address = [&](const Var& v) {   // (of the place the variable had)
        Node* object = mk_.unary("&", mk_.name(v.whole, v.whole->type), ir::pointer_to(v.whole->type));
        if (v.offset == 0) return object;
        return mk_.binary("+", mk_.cast(object, byte_at), mk_.lit(v.offset), byte_at);
    };
    const auto member = [&](const Var& v) -> Node* {
        const windows_records::Field* field = v.elem ? nullptr : v.record->at(static_cast<std::uint32_t>(v.offset), static_cast<std::uint32_t>(v.size));
        if (field == nullptr) return nullptr;
        const TypeP t = ir::class_type(field->size == 4 ? "int4" : "uint" + std::to_string(field->size));
        return mk_.select(mk_.name(v.whole, v.whole->type), ir::make_sym(ir::SymKind::Field, field->name, v.record->name, false, t), t);
    };
    for (Node* n : ir::walk(f.tree)) {
        const auto* a = ir::get<ir::Assign>(n);
        const auto* up = ir::get<ir::Unary>(n);
        const bool steps = up != nullptr && (up->op == "++" || up->op == "--");
        const Node* written = a != nullptr ? a->target : nullptr;
        ir::visit(*n, [&](auto& k) {
            k.each_child([&](Node*& child) {
                if (child == nullptr) return;
                if (const auto* u = ir::get<ir::Unary>(child); u != nullptr && u->op == "&")
                    if (const Var* v = var_of(strip(u->x)); v != nullptr && v->record != nullptr) {
                        Node* field = v->offset == 0 ? nullptr : member(*v);
                        child = field != nullptr ? mk_.unary("&", field, ir::pointer_to(field->type)) : address(*v);
                        return;
                    }
                const Var* v = var_of(child);
                if (v == nullptr || v->record == nullptr) return;
                if (v->elem) {
                    child = mk_.cast(address(*v), ir::pointer_to(v->elem));
                    return;
                }
                const TypeP type = v->offset == 0 && v->decl->sym == v->whole ? child->type : v->decl->type;
                Node* field = member(*v);
                if (field == nullptr) child = mk_.unary("*", mk_.cast(address(*v), ir::pointer_to(type ? type : ir::class_type("int4"))), type ? type : ir::class_type("int4"));
                else child = child == written || steps || !type || *type == *field->type ? field : mk_.cast(field, type);
            });
        });
    }
    for (Node* n : ir::walk(f.tree))
        if (const auto* l = ir::get<ir::Local>(n); l != nullptr && l->sym)
            if (const auto it = vars.find(l->sym->name); it != vars.end() && it->second.record != nullptr) n->kind = ir::Kind(std::in_place_type<ir::Empty>);
    return made;
}

// A record a call fills in, `GetBitmapSize(&bm); return bm.bmWidth;`, comes from the engine as its first bytes and a variable for each member read
// behind them: variables nobody writes. They are one object, as long as the room there is to the next variable or to the end of the frame.
std::size_t Recoverer::join_records(Fn& f) {
    const std::uint64_t rva = static_cast<std::uint64_t>(f.va) - base_;
    if (pointer_ != 4 || f.eh_info != 0 || in_.image == nullptr) return 0;
    struct Var {
        ir::Local* decl = nullptr;
        std::size_t read = 0, given = 0, other = 0;   // (given: its address, or an array as itself)
    };
    std::map<std::int64_t, Var, std::greater<>> vars;   // by how far below the frame's top each begins, the lowest in memory first
    const auto place_of = [](const Node* n) -> std::optional<std::int64_t> {
        const auto* nm = ir::get<ir::Name>(n);
        if (nm == nullptr || !nm->sym) return std::nullopt;
        const std::size_t k = nm->sym->name.rfind("Stack_");
        return k == std::string::npos ? std::nullopt : text::parse_int<std::int64_t>(std::string_view(nm->sym->name).substr(k + 6), 16);
    };
    for (Node* n : ir::walk(f.tree)) {
        auto* l = ir::get<ir::Local>(n);
        const std::size_t k = l != nullptr && l->sym ? l->sym->name.rfind("Stack_") : std::string::npos;
        if (k == std::string::npos) continue;
        const auto at = text::parse_int<std::int64_t>(std::string_view(l->sym->name).substr(k + 6), 16);
        if (!at) continue;
        if (vars.contains(*at)) return 0;   // (one place under two names)
        vars[*at].decl = l;
    }
    if (vars.size() < 2) return 0;
    const auto array_of = [](const Var& v) { return v.decl->type ? std::get_if<ir::ArrayType>(&v.decl->type->body) : nullptr; };
    std::set<const Node*> counted;
    const auto note = [&](const Node* x, std::size_t Var::*as) {
        if (const auto at = place_of(x); at && vars.contains(*at)) ++(vars[*at].*as), counted.insert(x);
    };
    for (Node* n : ir::walk(f.tree)) {
        if (const auto* a = ir::get<ir::Assign>(n)) note(strip(a->target), &Var::other);
        if (const auto* u = ir::get<ir::Unary>(n); u != nullptr && (u->op == "&" || u->op == "++" || u->op == "--")) note(strip(u->x), u->op == "&" ? &Var::given : &Var::other);
    }
    for (const Node* n : ir::walk(f.tree))
        if (const auto at = place_of(n); at && vars.contains(*at) && !counted.contains(n)) ++(array_of(vars[*at]) != nullptr ? vars[*at].given : vars[*at].read);
    const auto head = in_.image->read_rva(rva, 3);
    const std::int64_t top = head && head->size() == 3 && (*head)[0] == 0x55 && (*head)[1] == 0x8B && (*head)[2] == 0xEC ? 4 : 0;   // (push ebp / mov ebp, esp)
    struct Part {
        ir::SymP whole;
        TypeP whole_type, type;
        std::int64_t at = 0;
    };
    std::map<std::string, Part> parts;
    std::set<std::string> wholes;
    for (auto it = vars.begin(); it != vars.end(); ++it) {
        Var& first = it->second;
        if (first.decl->init != nullptr || first.given == 0 || first.other != 0 || first.read != 0) continue;
        const auto* a = array_of(first);
        const std::int64_t unit = a == nullptr ? 1 : scalar_bytes(a->elem);
        const std::int64_t own = a == nullptr ? scalar_bytes(first.decl->type) : a->count ? static_cast<std::int64_t>(*a->count) * unit : 0;
        auto next = std::next(it);
        if (own == 0 || unit == 0 || next == vars.end() || it->first - own != next->first) continue;
        std::vector<std::int64_t> members;
        for (; next != vars.end(); ++next) {
            const Var& v = next->second;
            if (v.decl->init != nullptr || array_of(v) != nullptr || v.read == 0 || v.given != 0 || v.other != 0) break;
            members.push_back(next->first);
        }
        const std::int64_t room = it->first - (next == vars.end() ? top : next->first);
        if (members.empty() || room % unit != 0 || room <= own) continue;
        const TypeP whole = ir::array_of(a == nullptr ? ir::class_type("uint1") : a->elem);
        std::get<ir::ArrayType>(const_cast<ir::Type&>(*whole).body).count = static_cast<std::uint64_t>(room / unit);
        for (const std::int64_t m : members) parts[vars[m].decl->sym->name] = {first.decl->sym, whole, vars[m].decl->type, it->first - m};
        first.decl->type = whole;
        wholes.insert(first.decl->sym->name);
    }
    if (parts.empty()) return 0;
    const TypeP bytes = ir::pointer_to(ir::class_type("uint1"));
    for (Node* n : ir::walk(f.tree)) {
        ir::visit(*n, [&](auto& k) {
            k.each_child([&](Node*& child) {
                if (child == nullptr) return;
                if (const auto* u = ir::get<ir::Unary>(child); u != nullptr && u->op == "&")
                    if (const auto* nm = ir::get<ir::Name>(strip(u->x)); nm != nullptr && nm->sym && wholes.contains(nm->sym->name)) child = mk_.name(nm->sym, bytes);
                const auto* nm = ir::get<ir::Name>(child);
                const auto part = nm != nullptr && nm->sym ? parts.find(nm->sym->name) : parts.end();
                if (part == parts.end()) return;
                const Part& p = part->second;
                child = mk_.unary("*", mk_.cast(mk_.binary("+", mk_.cast(mk_.name(p.whole, p.whole_type), bytes), mk_.lit(p.at), bytes), ir::pointer_to(p.type)), p.type);
            });
        });
    }
    for (Node* n : ir::walk(f.tree))
        if (const auto* l = ir::get<ir::Local>(n); l != nullptr && l->sym && parts.contains(l->sym->name)) n->kind = ir::Kind(std::in_place_type<ir::Empty>);
    return wholes.size();
}

// Where an inline function of the source ended in code built without optimisation there is a jump to the next instruction. `cb_inlined();`, a function that does
// nothing, stands there: what the source's did is written out before it, and the compiler makes the same jump of it again.
void Recoverer::mark_inlined() {
    std::size_t wanted = 0, placed = 0;
    for (Fn& f : fns_) {
        auto* m = ir::get<ir::MethodDecl>(f.tree);
        wanted += f.inlined.size();
        if (m == nullptr || f.synthetic || f.inlined.empty() || f.role == Role::Ctor || f.role == Role::Dtor) continue;   // (the constructors and destructors of bases and members are the compiler's own calls)
        struct Place {
            std::vector<Node*>* list = nullptr;    // the statement's own list
            Node* st = nullptr;
            std::vector<Node*>* inside = nullptr;  // an `if`, a loop: what comes first after its condition
            std::optional<std::size_t> parent;
            Va lo = 0;
        };
        std::vector<Place> places;
        const auto lowest = [](Node* n) {
            Va lo = 0;
            if (n == nullptr) return lo;
            for (const Node* x : ir::walk(n))
                if (x->origin)
                    if (const auto* a = std::get_if<ir::OriginAddresses>(x->origin.get()); a != nullptr)
                        for (const std::uint64_t at : a->at)
                            if (lo == 0 || static_cast<Va>(at) < lo) lo = static_cast<Va>(at);
            return lo;
        };
        std::function<void(std::vector<Node*>&, std::optional<std::size_t>)> read = [&](std::vector<Node*>& list, std::optional<std::size_t> parent) {
            for (Node* st : list) {
                if (ir::is<ir::Local>(st) || ir::is<ir::Comment>(st)) continue;
                const std::size_t here = places.size();
                places.push_back({&list, st, nullptr, parent, lowest(st)});
                const auto body_of = [&](ir::Suite& suite) -> std::vector<Node*>& {
                    std::vector<Node*> inner = ir::statements(suite);
                    suite = std::move(inner);
                    return std::get<std::vector<Node*>>(suite);
                };
                if (auto* i = ir::get<ir::If>(st)) {
                    const bool other = !ir::statements(i->orelse).empty();
                    places[here].inside = &body_of(i->then);
                    read(*places[here].inside, here);
                    if (other) read(body_of(i->orelse), here);
                } else if (auto* b = ir::get<ir::Block>(st)) {
                    places.pop_back();
                    read(b->stmts, parent);
                } else if (auto* w = ir::get<ir::While>(st)) {
                    places[here].inside = &body_of(w->body);
                    read(*places[here].inside, here);
                } else if (auto* d = ir::get<ir::DoWhile>(st)) {
                    read(body_of(d->body), here);
                } else if (auto* fr = ir::get<ir::For>(st)) {
                    places[here].inside = &body_of(fr->body);
                    read(*places[here].inside, here);
                } else if (auto* l = ir::get<ir::Labeled>(st)) {
                    places.pop_back();
                    read(body_of(l->body), parent);
                } else if (auto* sw = ir::get<ir::Switch>(st)) {
                    for (Node* c : sw->cases)
                        if (auto* cs = ir::get<ir::Case>(c)) read(cs->body, here);
                }
            }
        };
        auto& body = body_list(*m);
        read(body, std::nullopt);
        for (const analyze::conventions::InlinedEnd& e : f.inlined) {
            std::optional<std::size_t> last;   // (what the code did last before it)
            for (std::size_t k = 0; k < places.size(); ++k)
                if (places[k].lo != 0 && places[k].lo < e.at && (!last || places[k].lo >= places[*last].lo)) last = k;
            ir::Call ended;
            ended.sym = ir::make_sym(ir::SymKind::Function, "cb_inlined", std::nullopt, true);
            Node* mark = mk_.make(ir::ExprStmt{mk_.make(std::move(ended), ir::void_type())});
            if (e.last) {
                const bool left = !body.empty() && ir::is<ir::Return>(body.back());
                body.insert(left ? body.end() - 1 : body.end(), mark);
                ++placed;
                continue;
            }
            if (!last) {
                std::size_t top = 0;
                while (top < body.size() && (ir::is<ir::Local>(body[top]) || ir::is<ir::Comment>(body[top]))) ++top;
                body.insert(body.begin() + static_cast<std::ptrdiff_t>(top), mark);
                ++placed;
                continue;
            }
            std::size_t at = *last;
            // (jumped to from the conditions round that: it stands after them)
            const auto comes = [&](Va lo, Va hi) { return std::ranges::any_of(e.from, [&](Va v) { return v >= lo && v < hi; }); };
            bool after = places[at].inside == nullptr;
            if (!after && comes(places[at].lo, e.at)) after = true;
            while (after && places[at].parent && places[*places[at].parent].lo != 0 && comes(places[*places[at].parent].lo, places[at].lo)) at = *places[at].parent;
            if (!after) {
                places[at].inside->insert(places[at].inside->begin(), mark);
            } else {
                auto& list = *places[at].list;
                const auto it = std::ranges::find(list, places[at].st);
                if (it == list.end()) continue;
                list.insert(it + 1, mark);
            }
            ++placed;
        }
    }
    if (env::get("CB_CPP_L2_TRACE").has_value()) std::fprintf(stderr, "cpp_l2: %zu of %zu ends of inline functions marked\n", placed, wanted);
}

// `(unsigned)x > 0` where the code has `cmp x, 0` and `jbe`: the engine says `x != 0`, of which the compiler makes `je`.
void Recoverer::compare_with_zero() {
    std::size_t made = 0;
    for (Fn& f : fns_) {
        if (f.synthetic || f.above_zero.empty() || ir::get<ir::MethodDecl>(f.tree) == nullptr) continue;
        for (Node* n : ir::walk(f.tree)) {
            const auto* i = ir::get<ir::If>(n);
            const auto* w = ir::get<ir::While>(n);
            Node* cond = i != nullptr ? i->cond : w != nullptr ? w->cond : nullptr;
            if (cond == nullptr) continue;
            bool there = false;
            const auto here = [&](const Node* x) {
                if (const auto* o = x->origin ? std::get_if<ir::OriginAddresses>(x->origin.get()) : nullptr; o != nullptr)
                    there = there || std::ranges::any_of(o->at, [&](std::uint64_t at) { return f.above_zero.contains(static_cast<Va>(at)); });
            };
            here(n);
            std::vector<Node*> tests;
            for (Node* x : ir::walk(cond)) {
                here(x);
                if (const auto* b = ir::get<ir::Binary>(x); b != nullptr && (b->op == "==" || b->op == "!=" || b->op == "<" || b->op == "<=" || b->op == ">" || b->op == ">=")) tests.push_back(x);
            }
            if (!there || tests.size() != 1) continue;   // (of several, the addresses do not say which)
            auto* b = ir::get<ir::Binary>(tests.front());
            if ((b->op != "==" && b->op != "!=") || int_of(b->right) != 0 || scalar_bytes(b->left->type) != 4 || is_float(b->left->type)) continue;
            b->op = b->op == "!=" ? ">" : "<=";
            b->left = mk_.cast(b->left, ir::class_type("uint4"));
            b->right = mk_.lit(0, ir::class_type("int4"));
            ++made;
        }
    }
    if (env::get("CB_CPP_L2_TRACE").has_value()) std::fprintf(stderr, "cpp_l2: %zu comparisons with 0 are of numbers without a sign\n", made);
}

// The condition that holds where `x` does not.
Node* Recoverer::negated(Node* x) const {
    x = strip(x);
    if (const auto* u = ir::get<ir::Unary>(x); u != nullptr && u->op == "!") return u->x;
    if (const auto* b = ir::get<ir::Binary>(x); b != nullptr) {
        static const std::map<std::string, const char*, std::less<>> other = {{"==", "!="}, {"!=", "=="}, {"<", ">="}, {">=", "<"}, {">", "<="}, {"<=", ">"}};
        if (const auto it = other.find(b->op); it != other.end() && !is_float(b->left->type) && !is_float(b->right->type)) return mk_.binary(it->second, b->left, b->right, x->type);
        if (b->op == "&&" || b->op == "||") return mk_.binary(b->op == "&&" ? "||" : "&&", negated(b->left), negated(b->right), x->type);
        if (b->op == ",") return mk_.binary(",", b->left, negated(b->right), x->type);
    }
    return mk_.unary("!", x, ir::i32_type());
}

// The source's `goto`s to a label at the end of a function (analyze::conventions::gotos), where the tree has the same way round without them: `if (ok) { .. }` of
// `if (!ok) { goto done; } ..; done:`. Each leaves a jump of its own in code built without optimisation. All of a function's are written, or none.
void Recoverer::write_gotos() {
    std::size_t made = 0, wanted = 0;
    for (Fn& f : fns_) {
        auto* m = ir::get<ir::MethodDecl>(f.tree);
        if (m == nullptr || f.synthetic || f.gotos.empty() || f.eh_info != 0) continue;
        if (m->ret && !std::holds_alternative<ir::VoidType>(m->ret->body)) std::erase_if(f.gotos, [](const analyze::conventions::Goto& j) { return j.leaves; });   // (`return x;` is in the tree)
        if (f.gotos.empty()) continue;
        ++wanted;
        if (std::ranges::any_of(ir::walk(f.tree), [](const Node* n) { return ir::is<ir::Goto>(n) || ir::is<ir::Labeled>(n) || ir::is<ir::Try>(n); })) continue;
        const auto addresses = [](const Node* x, Va& first, Va& last) {
            if (const auto* o = x->origin ? std::get_if<ir::OriginAddresses>(x->origin.get()) : nullptr; o != nullptr)
                for (const std::uint64_t at : o->at) {
                    first = first == 0 ? static_cast<Va>(at) : std::min(first, static_cast<Va>(at));
                    last = std::max(last, static_cast<Va>(at));
                }
        };
        const auto range = [&](Node* root) {   // (0 and 0: no address is known)
            std::pair<Va, Va> r{0, 0};
            for (const Node* x : ir::walk(root)) addresses(x, r.first, r.second);
            return r;
        };
        auto& body = body_list(*m);
        const auto named = std::ranges::find(f.gotos, false, &analyze::conventions::Goto::leaves);
        const Va label = named != f.gotos.end() ? named->label : f.gotos.front().label;
        std::size_t place = body.size();
        for (std::size_t k = body.size(); k-- > 0;)
            if (!ir::is<ir::Local>(body[k]) && range(body[k]).first >= label) place = k;
        if (place == body.size() && !body.empty() && ir::is<ir::Return>(body.back())) {
            if (range(body.back()).first != 0) continue;   // (what it gives back is worked out before the label)
            --place;
        }
        bool parted = true;
        for (std::size_t k = 0; k < body.size(); ++k)
            if (const auto r = range(body[k]); r.first != 0 && (k < place ? r.second >= label : r.first < label)) parted = false;
        if (!parted) continue;
        const auto jump = [&] { return mk_.make(ir::Goto{"done"}); };
        const auto is_mark = [](const Node* st) {
            const auto* e = ir::get<ir::ExprStmt>(st);
            const auto* c = e != nullptr ? ir::get<ir::Call>(e->expr) : nullptr;
            return c != nullptr && c->sym && c->sym->name == "cb_inlined";
        };
        std::function<std::optional<std::vector<Node*>>(std::vector<Node*>, std::size_t)> with = [&](std::vector<Node*> list, std::size_t g) -> std::optional<std::vector<Node*>> {
            const analyze::conventions::Goto& j = f.gotos[g];
            const bool last = g + 1 == f.gotos.size();
            if (!j.chosen) {   // (the last thing done before the label)
                if (!last) return std::nullopt;
                for (Node* st : list)
                    if (range(st).second > j.at) return std::nullopt;
                list.push_back(jump());
                return list;
            }
            std::vector<Node*> marks;   // (the ends of inline functions after it: where the condition does not hold the code goes past them)
            for (; !list.empty() && range(list.back()).first == 0 && is_mark(list.back()); list.pop_back()) marks.insert(marks.begin(), list.back());
            auto* i = list.empty() ? nullptr : ir::get<ir::If>(list.back());
            if (i == nullptr) return std::nullopt;
            const bool turn = !ir::statements(i->then).empty();   // (`if (c) {} else { .. }`: as it is)
            if (turn && !ir::statements(i->orelse).empty()) return std::nullopt;
            Va first = 0, tested = 0;
            addresses(list.back(), first, tested);
            for (const Node* x : ir::walk(i->cond)) addresses(x, first, tested);
            if (tested == 0 || tested > j.at || (g > 0 && first < f.gotos[g - 1].at)) return std::nullopt;
            std::vector<Node*> then = ir::statements(turn ? i->then : i->orelse);
            while (then.size() == 1 && ir::is<ir::Block>(then.front())) then = ir::get<ir::Block>(then.front())->stmts;
            for (Node* st : then)
                if (const Va at = range(st).first; at != 0 && at < j.at) return std::nullopt;
            then.insert(then.end(), marks.begin(), marks.end());
            ir::If turned;
            turned.cond = turn ? negated(i->cond) : i->cond;
            turned.then = std::vector<Node*>{j.leaves ? mk_.make(ir::Return{}) : jump()};
            const std::shared_ptr<const ir::Origin> origin = list.back()->origin;
            list.pop_back();
            const auto put = [&](std::vector<Node*> other) {
                turned.orelse = std::move(other);
                Node* st = mk_.make(std::move(turned));
                st->origin = origin;
                list.push_back(st);
            };
            if (j.otherwise == 0) {   // `if (!c) { goto done; } ..`
                put({});
                list.insert(list.end(), then.begin(), then.end());
                return last ? std::optional(std::move(list)) : with(std::move(list), g + 1);
            }
            if (j.otherwise == label) {   // ( .. `else`, and that is all before the label)
                std::optional<std::vector<Node*>> other = last ? std::optional(std::move(then)) : with(std::move(then), g + 1);
                if (!other) return std::nullopt;
                put(std::move(*other));
                return list;
            }
            if (!last && g + 2 == f.gotos.size() && !f.gotos[g + 1].chosen && j.otherwise == f.gotos[g + 1].at) {   // ( .. `else`, and then a `goto` to the label that follows)
                put(std::move(then));
                return with(std::move(list), g + 1);
            }
            return std::nullopt;
        };
        std::optional<std::vector<Node*>> before = with(std::vector<Node*>(body.begin(), body.begin() + static_cast<std::ptrdiff_t>(place)), 0);
        if (!before) continue;
        if (named != f.gotos.end()) before->push_back(mk_.make(ir::Labeled{"done", std::vector<Node*>{}}));
        before->insert(before->end(), body.begin() + static_cast<std::ptrdiff_t>(place), body.end());
        body = std::move(*before);
        ++made;
    }
    if (env::get("CB_CPP_L2_TRACE").has_value()) std::fprintf(stderr, "cpp_l2: the jumps to a label at the end are written in %zu of %zu functions\n", made, wanted);
}

// The part of a returned value that is `bytes` (1, 2) wide, where the rest is what the register held before, or nothing: null where the value is a whole one.
// (sure: the code set that part of the register alone, which it does for no wider value)
Node* Recoverer::low_part(Node* x, int bytes, bool& sure) const {
    sure = false;
    const std::int64_t mask = bytes == 1 ? 0xFF : 0xFFFF;
    const auto small = [&](Node* v) { return scalar_bytes(v->type) == bytes ? v : mk_.cast(v, ir::class_type(bytes == 1 ? "uint1" : "uint2")); };
    while (x != nullptr) {
        if (scalar_bytes(x->type) == bytes) return x;
        if (auto* cs = ir::get<ir::Cast>(x)) {
            x = cs->x;
            continue;
        }
        if (auto* b = ir::get<ir::Binary>(x); b != nullptr && b->op == "&")
            if (const auto v = int_of(strip(b->right)); v && *v == mask) return small(b->left);
        if (auto* b = ir::get<ir::Binary>(x); b != nullptr && (b->op == "&" || b->op == "<<"))   // (the part was cleared: `xor al, al`)
            if (const auto v = int_of(strip(b->right)); v && (b->op == "&" ? (*v & 0xFFFFFFFF) == (~mask & 0xFFFFFFFF) : *v == bytes * 8)) {
                sure = b->op == "&";
                return mk_.lit(0);
            }
        if (const auto v = int_of(x); v && *v >= 0 && *v <= mask) return x;
        if (auto* c = ir::get<ir::Call>(x); c != nullptr && c->args.size() == 2) {
            const auto* to = c->target != nullptr ? ir::get<ir::Name>(c->target) : nullptr;
            const std::string name = to != nullptr && to->sym ? to->sym->name : c->sym ? c->sym->name : std::string();
            if (name == (bytes == 1 ? "CONCAT31" : "CONCAT22")) {
                sure = true;
                return ir::is<ir::Lit>(c->args[1]) ? c->args[1] : small(c->args[1]);
            }
        }
        return nullptr;
    }
    return nullptr;
}

// Two arguments as one structure of eight bytes: where the second is in memory right after the first, the structure that is there.
Node* Recoverer::as_pair(Node* first, Node* second, const ir::MethodDecl& in) const {
    const TypeP pair = ir::class_type("cb_pair");
    const auto bare = [](Node* x) {
        x = strip(x);
        while (auto* cs = ir::get<ir::Cast>(x)) x = strip(cs->x);
        return x;
    };
    const std::function<bool(Node*, Node*)> same = [&](Node* a, Node* b) -> bool {
        a = bare(a), b = bare(b);
        if (a->kind.index() != b->kind.index()) return false;
        if (const auto* x = ir::get<ir::Name>(a)) return x->sym && ir::get<ir::Name>(b)->sym && x->sym->name == ir::get<ir::Name>(b)->sym->name;
        if (ir::is<ir::This>(a)) return true;
        if (const auto* x = ir::get<ir::Select>(a)) return x->sym && ir::get<ir::Select>(b)->sym && x->sym->name == ir::get<ir::Select>(b)->sym->name && same(x->obj, ir::get<ir::Select>(b)->obj);
        if (const auto* x = ir::get<ir::Unary>(a)) return (x->op == "*" || x->op == "&") && x->op == ir::get<ir::Unary>(b)->op && same(x->x, ir::get<ir::Unary>(b)->x);
        const auto n = int_of(a), m = int_of(b);
        return n && m && *n == *m;
    };
    Node *a = bare(first), *b = bare(second);
    bool next = false;
    const auto at = [&](Node* n) -> std::optional<std::size_t> {
        const auto* nm = ir::get<ir::Name>(n);
        for (std::size_t k = 0; nm != nullptr && nm->sym && k < in.params.size(); ++k)
            if (const auto* p = ir::get<ir::Param>(in.params[k]); p != nullptr && p->sym && p->sym->name == nm->sym->name) return k;
        return std::nullopt;
    };
    if (const auto i = at(a), j = at(b); i && j) next = *j == *i + 1 && scalar_bytes(ir::get<ir::Param>(in.params[*i])->type) == 4 && scalar_bytes(ir::get<ir::Param>(in.params[*j])->type) == 4;
    if (const auto *x = ir::get<ir::Select>(a), *y = ir::get<ir::Select>(b); x != nullptr && y != nullptr && x->sym && y->sym && same(x->obj, y->obj)) {
        const std::string &m = x->sym->name, &n = y->sym->name;
        if (m == "first" && n == "second" && x->obj->type && x->obj->type->body.index() == pair->body.index()) return x->obj;
        next = (m == "left" && n == "top") || (m == "right" && n == "bottom") || (m == "x" && n == "y");
        const auto offset = [](const std::string& s) -> std::int64_t {
            std::int64_t v = -1;
            if (!s.starts_with("f_")) return -1;
            const auto r = std::from_chars(s.data() + 2, s.data() + s.size(), v, 16);
            return r.ec == std::errc() && r.ptr == s.data() + s.size() ? v : -1;
        };
        next = next || (offset(m) >= 0 && offset(n) == offset(m) + 4);
    }
    if (const auto *x = ir::get<ir::Unary>(a), *y = ir::get<ir::Unary>(b); x != nullptr && y != nullptr && x->op == "*" && y->op == "*") {   // *(int *)(p + 16), *(int *)(p + 20)
        const auto split = [&](Node* n) -> std::pair<Node*, std::int64_t> {
            n = bare(n);
            if (const auto* s = ir::get<ir::Binary>(n); s != nullptr && s->op == "+" && !ptr_of(strip(s->left)->type))
                if (const auto k = int_of(bare(s->right))) return {s->left, *k};
            return {n, 0};
        };
        const auto [p, i] = split(x->x);
        const auto [q, j] = split(y->x);
        next = scalar_bytes(a->type) == 4 && scalar_bytes(b->type) == 4 && j == i + 4 && same(p, q);
    }
    if (next) return mk_.unary("*", mk_.cast(mk_.unary("&", a, ir::pointer_to(a->type)), ir::pointer_to(pair)), pair);
    ir::Call made;
    made.sym = ir::make_sym(ir::SymKind::Function, "cb_pair_of", std::nullopt, true);
    made.args = {mk_.cast(first, ir::i32_type()), mk_.cast(second, ir::i32_type())};
    return mk_.make(std::move(made), pair);
}

// A POINT by value looks like two numbers to who is called; who calls shows that it is one thing. Both say so then: `f(0x201, *(cb_pair *)&a2)`, `a2.first`.
void Recoverer::pairs_by_value() {
    std::map<Va, std::set<std::size_t>> wanted;
    for (const Fn& f : fns_)
        for (const auto& p : f.pairs) wanted[static_cast<Va>(p.called)].insert(p.before);
    const auto method = [&](Va va) -> ir::MethodDecl* {
        const auto it = fn_at_.find(va);
        if (it == fn_at_.end()) return nullptr;
        const Fn& g = fns_[it->second];
        if (g.printf || g.synthetic || !g.thunk_to.empty() || (g.role != Role::Free && g.role != Role::Method)) return nullptr;
        return ir::get<ir::MethodDecl>(g.tree);
    };
    for (const Fn& f : fns_)   // (every call gives as many as the function takes)
        for (const Node* n : ir::walk(f.tree))
            if (const auto* c = ir::get<ir::Call>(n))
                if (const auto to = called_by(*c); to && wanted.contains(*to))
                    if (const auto* m = method(*to); m == nullptr || m->params.size() != c->args.size()) wanted.erase(*to);
    const TypeP pair = ir::class_type("cb_pair"), number = ir::i32_type();
    std::map<Va, std::vector<std::size_t>> made;   // (the places, last first)
    for (const auto& [va, places] : wanted) {
        auto* m = method(va);
        if (m == nullptr) continue;
        Fn& g = fns_[fn_at_.at(va)];
        std::size_t above = m->params.size();
        for (auto it = places.rbegin(); it != places.rend(); ++it) {
            const std::size_t k = *it;
            if (k + 2 > above) continue;
            auto *p = ir::get<ir::Param>(m->params[k]), *q = ir::get<ir::Param>(m->params[k + 1]);
            const auto word = [](const ir::Param* x) { return x != nullptr && x->sym && x->type && !ptr_of(x->type) && !is_float(x->type) && scalar_bytes(x->type) == 4; };
            if (!word(p) || !word(q)) continue;
            const std::string one = p->sym->name, two = q->sym->name;
            bool plain = true;   // (only read)
            for (const Node* n : ir::walk(g.tree)) {
                if (const auto* a = ir::get<ir::Assign>(n); a != nullptr && (is_name(strip(a->target), one) || is_name(strip(a->target), two))) plain = false;
                if (const auto* u = ir::get<ir::Unary>(n); u != nullptr && (u->op == "&" || u->op == "++" || u->op == "--") && (is_name(strip(u->x), one) || is_name(strip(u->x), two))) plain = false;
            }
            if (!plain) continue;
            const TypeP first = p->type, second = q->type;
            const ir::SymP whole = ir::make_sym(ir::SymKind::Param, one, std::nullopt, false, pair);
            const std::function<void(Node*&)> read = [&](Node*& n) {
                if (n == nullptr) return;
                const bool a = is_name(n, one), b = !a && is_name(n, two);
                if (a || b) {
                    const ir::SymP field = ir::make_sym(ir::SymKind::Field, a ? "first" : "second", "cb_pair", false, number);
                    n = mk_.cast(mk_.select(mk_.name(whole, pair), field, number), a ? first : second);
                    return;
                }
                ir::visit(*n, [&](auto& x) { x.each_child([&](Node*& child) { read(child); }); });
            };
            for (Node*& s : body_list(*m)) read(s);
            p->sym = whole;
            p->type = pair;
            m->params.erase(m->params.begin() + static_cast<std::ptrdiff_t>(k) + 1);
            made[va].push_back(k);
            above = k;
        }
    }
    for (Fn& f : fns_) {
        const auto* in = ir::get<ir::MethodDecl>(f.tree);
        if (in == nullptr) continue;
        for (Node* n : ir::walk(f.tree)) {
            auto* c = ir::get<ir::Call>(n);
            const auto to = c != nullptr ? called_by(*c) : std::nullopt;
            const auto it = to ? made.find(*to) : made.end();
            if (it == made.end()) continue;
            for (const std::size_t k : it->second) {
                c->args[k] = as_pair(c->args[k], c->args[k + 1], *in);
                c->args.erase(c->args.begin() + static_cast<std::ptrdiff_t>(k) + 1);
            }
        }
    }
    // the system's functions that take one (PtInRect, ChildWindowFromPoint), and a variable it is put in first
    std::size_t imports = 0, variables = 0;
    for (Fn& f : fns_) {
        auto* m = ir::get<ir::MethodDecl>(f.tree);
        if (m == nullptr || f.synthetic || f.pairs.empty()) continue;
        std::map<std::pair<Va, std::size_t>, std::vector<const analyze::conventions::PairHandedOn*>> given;
        for (const auto& p : f.pairs) given[{static_cast<Va>(p.called), p.before}].push_back(&p);
        for (const auto& [to, all] : given) {
            std::vector<ir::Call*> calls;
            for (Node* n : ir::walk(f.tree))
                if (auto* c = ir::get<ir::Call>(n); c != nullptr && called_by(*c) == to.first) calls.push_back(c);
            if (calls.size() != all.size()) continue;   // (one of them is given two numbers)
            const std::size_t k = to.second;
            for (ir::Call* c : calls) {
                const auto is_one = [](const Node* x) { const auto* t = x->type ? std::get_if<ir::ClassType>(&x->type->body) : nullptr; return t != nullptr && t->name == "cb_pair"; };
                if (!fn_at_.contains(to.first) && c->args.size() > k + 1 && !is_one(c->args[k])) {
                    Node* one = as_pair(c->args[k], c->args[k + 1], *m);
                    if (ir::is<ir::Call>(one)) continue;   // (two numbers of different places)
                    c->args[k] = one;
                    c->args.erase(c->args.begin() + static_cast<std::ptrdiff_t>(k) + 1);
                    ++imports;
                }
                if (calls.size() != 1 || all.front()->copied == 0 || c->args.size() <= k || !is_one(c->args[k]) || ir::is<ir::Call>(c->args[k])) continue;
                bool there = false;   // (the tree has the variable)
                for (const Node* x : ir::walk(c->args[k]))
                    if (const auto* nm = ir::get<ir::Name>(x); nm != nullptr && nm->sym && nm->sym->name.find("Stack") != std::string::npos) there = true;
                if (there) continue;
                std::vector<Node*>* list = nullptr;
                std::size_t at = 0;
                const std::function<bool(std::vector<Node*>&)> find = [&](std::vector<Node*>& in) {
                    for (std::size_t j = 0; j < in.size(); ++j) {
                        if (std::ranges::none_of(ir::walk(in[j]), [&](const Node* x) { return ir::get<ir::Call>(x) == c; })) continue;
                        list = &in, at = j;
                        const auto inside = [&](ir::Suite& suite) {
                            std::vector<Node*> inner = ir::statements(suite);
                            suite = std::move(inner);
                            find(std::get<std::vector<Node*>>(suite));
                        };
                        if (auto* i = ir::get<ir::If>(in[j])) inside(i->then), inside(i->orelse);
                        else if (auto* b = ir::get<ir::Block>(in[j])) find(b->stmts);
                        else if (ir::is<ir::While>(in[j]) || ir::is<ir::DoWhile>(in[j]) || ir::is<ir::For>(in[j]) || ir::is<ir::Switch>(in[j]) || ir::is<ir::Try>(in[j]) || ir::is<ir::Labeled>(in[j])) list = nullptr;
                        return true;
                    }
                    return false;
                };
                find(body_list(*m));
                if (list == nullptr) continue;
                std::set<std::string> taken;
                for (const Node* x : ir::walk(f.tree)) {
                    if (const auto* nm = ir::get<ir::Name>(x); nm != nullptr && nm->sym) taken.insert(nm->sym->name);
                    if (const auto* l = ir::get<ir::Local>(x); l != nullptr && l->sym) taken.insert(l->sym->name);
                }
                std::string name = "pair";
                for (int j = 1; taken.contains(name); ++j) name = std::format("pair{}", j);
                const ir::SymP variable = ir::make_sym(ir::SymKind::Local, name, std::nullopt, false, pair);
                ir::Assign set;
                set.target = mk_.name(variable, pair);
                set.value = c->args[k];
                c->args[k] = mk_.name(variable, pair);
                Node* st = mk_.make(ir::ExprStmt{mk_.make(std::move(set), pair)});
                st->origin = std::make_shared<const ir::Origin>(ir::OriginAddresses{{static_cast<std::uint64_t>(all.front()->copied)}});
                list->insert(list->begin() + static_cast<std::ptrdiff_t>(at), st);
                ir::Local l;
                l.sym = variable;
                l.type = pair;
                auto& body = body_list(*m);
                body.insert(body.begin(), mk_.make(std::move(l)));
                ++variables;
            }
        }
    }
    if (env::get("CB_CPP_L2_TRACE").has_value())
        std::fprintf(stderr, "cpp_l2: %zu functions are given a structure of eight bytes, and so are %zu calls of the system's; %zu are put in a variable first\n", made.size(), imports, variables);
}

// `if (x) { if (y) return 1; } return 0;` is `return x && y ? 1 : 0;` where the code has one way out for both.
void Recoverer::returned_choices() {
    std::size_t made = 0;
    for (Fn& f : fns_) {
        auto* m = ir::get<ir::MethodDecl>(f.tree);
        if (m == nullptr || f.synthetic || !f.choice) continue;
        auto& body = body_list(*m);
        // (the one statement there is)
        std::function<Node*(const ir::Suite&)> only;
        const auto inside = [&](Node* st) -> Node* {
            while (st != nullptr && ir::is<ir::Block>(st)) {
                const auto* b = ir::get<ir::Block>(st);
                if (b->stmts.size() != 1) return nullptr;
                st = b->stmts.front();
            }
            return st;
        };
        only = [&](const ir::Suite& s) -> Node* {
            const std::vector<Node*> list = ir::statements(s);
            return list.size() == 1 ? inside(list.front()) : nullptr;
        };
        const auto given = [](Node* st) -> Node* {
            const auto* r = st != nullptr ? ir::get<ir::Return>(st) : nullptr;
            return r != nullptr ? r->expr : nullptr;
        };
        if (body.empty()) continue;
        Node* other = given(body.back());
        std::size_t at = body.size() - 1;
        if (other != nullptr && at > 0) --at;
        auto* i = ir::get<ir::If>(body[at]);
        if (i == nullptr) continue;
        if (other == nullptr) other = given(only(i->orelse));
        else if (!ir::statements(i->orelse).empty()) continue;
        if (other == nullptr) continue;
        Node* cond = i->cond;
        Node* then = only(i->then);
        while (then != nullptr) {
            const auto* next = ir::get<ir::If>(then);
            if (next == nullptr) break;
            if (at + 1 != body.size() - 1 || !ir::statements(next->orelse).empty()) then = nullptr;
            else cond = mk_.binary("&&", cond, next->cond, ir::i32_type()), then = only(next->then);
        }
        Node* value = given(then);
        if (value == nullptr) continue;
        const auto number = [](Node* x) {
            x = strip(x);
            while (const auto* cs = ir::get<ir::Cast>(x)) x = strip(cs->x);
            return int_of(x);
        };
        const auto a = number(value), b = number(other);
        if (f.choice->first && b && static_cast<std::int32_t>(*b) == *f.choice->first && (!a || static_cast<std::int32_t>(*a) != *f.choice->first)) {
            cond = mk_.unary("!", cond, ir::i32_type());
            std::swap(value, other);
        }
        ir::Return back;
        back.expr = mk_.make(ir::Cond{cond, value, other}, value->type);
        Node* st = mk_.make(std::move(back));
        st->origin = body.back()->origin;
        body.erase(body.begin() + static_cast<std::ptrdiff_t>(at), body.end());
        body.push_back(st);
        ++made;
    }
    if (env::get("CB_CPP_L2_TRACE").has_value()) std::fprintf(stderr, "cpp_l2: %zu functions return one of two values by a condition\n", made);
}

// Where in the frame the code puts what an assignment works out (0: the code does not say).
std::int64_t Recoverer::place_of(const Fn& f, Node* st) const {
    const Va last = last_origin(st);
    for (const analyze::conventions::FrameStore& s : f.frame_puts)
        if (last != 0 && s.since <= last && last <= s.at) return s.place;
    return 0;
}

// `iVar1 = GlobalLock(h); iVar1 = iVar1->f_8;` with two places in the frame is two variables of the source. Where the second is set in a list of statements outside every
// loop, and the variable is read nowhere after that list, what comes from there on is the second.
void Recoverer::split_variables(Fn& f) {
    for (const Node* n : ir::walk(f.tree))
        if (ir::is<ir::Goto>(n) || ir::is<ir::Labeled>(n) || ir::is<ir::Try>(n)) return;
    auto& body = body_list(*ir::get<ir::MethodDecl>(f.tree));
    const auto assigned = [](Node* st) -> ir::Name* {
        auto* e = ir::get<ir::ExprStmt>(st);
        auto* a = e != nullptr ? ir::get<ir::Assign>(e->expr) : nullptr;
        auto* nm = a != nullptr && !a->op ? ir::get<ir::Name>(strip(a->target)) : nullptr;
        return nm != nullptr && nm->sym ? nm : nullptr;
    };
    std::map<std::string, Node*> decls;
    std::set<std::string> taken;
    for (Node* st : body)
        if (const auto* l = ir::get<ir::Local>(st); l != nullptr && l->sym && l->init == nullptr && (ptr_of(l->type) || scalar_bytes(l->type) > 0) && l->sym->name.find("Stack_") == std::string::npos)
            decls.emplace(l->sym->name, st);
    for (const Node* n : ir::walk(f.tree)) {
        if (const auto* nm = ir::get<ir::Name>(n); nm != nullptr && nm->sym) taken.insert(nm->sym->name);
        if (const auto* l = ir::get<ir::Local>(n); l != nullptr && l->sym) taken.insert(l->sym->name);
    }
    for (const auto& [v, decl] : decls) {
        const auto names = [&, &v = v](Node* st) {
            for (const Node* x : ir::walk(st))
                if (is_name(x, v)) return true;
            return false;
        };
        std::int64_t now = 0;
        std::vector<Node*> second;   // (what is the second variable's: the statement that sets it, and those after it)
        bool sure = true;
        std::function<void(std::vector<Node*>&, bool)> look = [&, &v = v](std::vector<Node*>& list, bool nothing_after) {
            for (std::size_t k = 0; k < list.size() && sure; ++k) {
                Node* st = list[k];
                if (const auto* nm = assigned(st); nm != nullptr && nm->sym->name == v) {
                    const std::int64_t place = place_of(f, st);
                    if (place == 0) sure = false;
                    else if (now == 0) now = place;
                    else if (place != now && second.empty() && nothing_after) second.assign(list.begin() + static_cast<std::ptrdiff_t>(k), list.end()), now = place;
                    else if (place != now) sure = false;
                    continue;
                }
                if (!names(st)) continue;
                const bool after = nothing_after && second.empty() && std::none_of(list.begin() + static_cast<std::ptrdiff_t>(k) + 1, list.end(), names);
                if (auto* i = ir::get<ir::If>(st)) {
                    const std::int64_t before = now;
                    const bool had = !second.empty();
                    std::vector<Node*> inner = ir::statements(i->then);
                    look(inner, after);
                    const std::int64_t then = now;
                    now = before;
                    inner = ir::statements(i->orelse);
                    look(inner, after && second.empty());
                    if (second.empty() || had) {   // (one variable here: both ways put it in one place)
                        if (then != 0 && now != 0 && then != now) sure = false;
                        if (now == 0) now = then;
                    }
                } else if (auto* b = ir::get<ir::Block>(st)) {
                    look(b->stmts, after);
                } else {
                    for (Node* x : ir::walk(st))   // (a loop, a switch: it may set the variable it has)
                        if (const auto* nm = assigned(x); nm != nullptr && nm->sym->name == v) {
                            const std::int64_t place = place_of(f, x);
                            if (place == 0 || (now != 0 && place != now)) sure = false;
                            else now = place;
                        }
                }
            }
        };
        look(body, true);
        if (!sure || second.empty()) continue;
        std::string name;
        for (int k = 1; name.empty() || taken.contains(name); ++k) name = std::format("{}_{}", v, k);
        taken.insert(name);
        ir::Local made = *ir::get<ir::Local>(decl);
        const ir::SymP sym = ir::make_sym(ir::SymKind::Local, name, std::nullopt, false, made.type);
        made.sym = sym;
        assigned(second.front())->sym = sym;   // (what the first statement works its value out of is still the first variable)
        for (std::size_t k = 1; k < second.size(); ++k)
            for (Node* x : ir::walk(second[k]))
                if (is_name(x, v)) ir::get<ir::Name>(x)->sym = sym;
        body.insert(std::ranges::find(body, decl) + 1, mk_.make(std::move(made)));
    }
}

// Without optimisation Visual C++ 4 orders the variables of a frame by their names (analyze::conventions::frame_group). The names here are made up in any case: where
// those of a function's variables would put them elsewhere than the original has them, they get numbers that put them there.
void Recoverer::place_variables() {
    std::size_t looked = 0, renamed = 0;
    for (Fn& f : fns_) {
        auto* m = ir::get<ir::MethodDecl>(f.tree);
        if (m == nullptr || f.synthetic || f.frame_puts.empty()) continue;
        split_variables(f);
        struct Var {
            std::string name;
            Node* decl = nullptr;
            std::optional<std::int64_t> place;
            bool unlike = false, made = false;
        };
        std::vector<Var> vars;
        std::set<std::string> taken;
        bool twice = false;
        for (Node* n : ir::walk(f.tree)) {
            if (const auto* l = ir::get<ir::Local>(n); l != nullptr && l->sym) {
                twice = twice || std::ranges::any_of(vars, [&](const Var& v) { return v.name == l->sym->name; });
                vars.push_back({l->sym->name, n, std::nullopt, false, l->init != nullptr});
            }
            if (const auto* nm = ir::get<ir::Name>(n); nm != nullptr && nm->sym) taken.insert(nm->sym->name);
        }
        for (const Node* p : m->params)
            if (const auto* q = ir::get<ir::Param>(p); q != nullptr && q->sym) taken.insert(q->sym->name);
        if (twice || vars.empty()) continue;
        const auto var = [&](const std::string& name) -> Var* {
            const auto it = std::ranges::find(vars, name, &Var::name);
            return it == vars.end() ? nullptr : &*it;
        };
        const auto at_place = [](Var& v, std::int64_t place) {
            if (v.place && *v.place != place) v.unlike = true;
            v.place = place;
        };
        for (Var& v : vars)   // (the decompiler counts from where the return address is: 4 more than EBP)
            if (const auto at = v.name.find("Stack_"); at != std::string::npos) {
                std::int64_t off = 0;
                const char* from = v.name.data() + at + 6;
                const auto read = std::from_chars(from, v.name.data() + v.name.size(), off, 16);
                if (read.ec == std::errc() && read.ptr != from && off > 4) at_place(v, 4 - off);
            }
        for (Node* n : ir::walk(f.tree)) {
            const auto* e = ir::get<ir::ExprStmt>(n);
            const auto* a = e != nullptr ? ir::get<ir::Assign>(e->expr) : nullptr;
            const auto* nm = a != nullptr && !a->op ? ir::get<ir::Name>(strip(a->target)) : nullptr;
            Var* v = nm != nullptr && nm->sym ? var(nm->sym->name) : nullptr;
            if (v == nullptr || v->name.find("Stack_") != std::string::npos) continue;
            if (const std::int64_t place = place_of(f, n); place != 0) at_place(*v, place);
        }
        ++looked;
        std::optional<std::int64_t> self;
        for (const analyze::conventions::FrameStore& s : f.frame_puts)
            if (s.object) self = s.place;
        // what is known, from EBP down; the others after them
        std::vector<Var*> order;
        for (Var& v : vars) {
            if (v.unlike) v.place.reset();
            order.push_back(&v);
        }
        std::ranges::stable_sort(order, [](const Var* a, const Var* b) { return a->place.value_or(INT64_MIN) > b->place.value_or(INT64_MIN); });
        if (!order.front()->place) continue;
        std::size_t above = 0;   // (those between EBP and the object)
        while (self && above < order.size() && order[above]->place && *order[above]->place > *self) ++above;
        const int own = analyze::conventions::frame_group("this");
        const std::size_t room_above = self ? static_cast<std::size_t>(own) + 1 : 16, room_below = self ? 15 - static_cast<std::size_t>(own) : 0;
        if (!self) above = order.size();
        if (above > room_above || order.size() - above > room_below) continue;
        // as it is?
        bool right = true;
        for (std::size_t i = 0; i < order.size(); ++i) {
            const int g = analyze::conventions::frame_group(order[i]->name);
            if (i > 0 && g <= analyze::conventions::frame_group(order[i - 1]->name)) right = false;
            if (self && (i < above ? g > own : g <= own)) right = false;
        }
        if (right) continue;
        std::map<std::string, std::string> names;
        int from = 0;
        bool found = true;
        for (std::size_t i = 0; i < order.size() && found; ++i) {
            if (self && i == above) from = own + 1;
            const std::size_t after = (i < above ? above : order.size()) - i - 1;   // (those still to come in this part)
            const int to = (self && i < above ? own : 15) - static_cast<int>(after);
            const auto fits = [&](const std::string& name) {
                const int g = analyze::conventions::frame_group(name);
                return g >= from && g <= to;
            };
            std::string name = order[i]->name;
            if (!fits(name)) {
                std::string stem = name.substr(0, name.find("Stack_") == std::string::npos ? name.size() : name.find("Stack_") + 5);
                while (stem.size() > 1 && stem.back() >= '0' && stem.back() <= '9') stem.pop_back();
                found = false;
                // (the nearest group that fits, so that room is left for the rest)
                for (int g = from; g <= to && !found; ++g)
                    for (int k = 1; k <= 60 && !found; ++k) {
                        name = stem + std::to_string(k);
                        found = analyze::conventions::frame_group(name) == g && !taken.contains(name);
                    }
            }
            if (!found) break;
            from = analyze::conventions::frame_group(name) + 1;
            taken.insert(name);
            if (name != order[i]->name) names[order[i]->name] = name;
        }
        if (!found) continue;
        std::set<ir::Sym*> syms;
        for (Node* n : ir::walk(f.tree)) {
            if (auto* l = ir::get<ir::Local>(n); l != nullptr && l->sym) syms.insert(l->sym.get());
            if (auto* nm = ir::get<ir::Name>(n); nm != nullptr && nm->sym && nm->sym->kind != ir::SymKind::Function) syms.insert(nm->sym.get());
        }
        for (ir::Sym* s : syms)
            if (const auto it = names.find(s->name); it != names.end()) s->name = it->second;
        ++renamed;
    }
    if (env::get("CB_CPP_L2_TRACE").has_value()) std::fprintf(stderr, "cpp_l2: variables named for their places in %zu of %zu functions\n", renamed, looked);
}

// The variables nothing reads any more, and what was put in them where that does nothing else.
void Recoverer::drop_unread(Fn& f) {
    std::map<std::string, std::size_t> reads;
    std::map<std::string, std::vector<Node*>> sets;
    const auto named = [](const Node* x) {
        x = strip(x);
        const auto* nm = ir::get<ir::Name>(x);
        return nm != nullptr && nm->sym ? nm->sym->name : std::string();
    };
    std::set<const Node*> targets;
    for (Node* n : ir::walk(f.tree)) {
        if (auto* e = ir::get<ir::ExprStmt>(n))
            if (const auto* a = ir::get<ir::Assign>(e->expr); a != nullptr && !a->op && !named(a->target).empty()) sets[named(a->target)].push_back(n), targets.insert(strip(a->target));
        if (const auto* nm = ir::get<ir::Name>(n); nm != nullptr && nm->sym && !targets.contains(n)) ++reads[nm->sym->name];
    }
    const auto quiet = [](Node* x) {
        for (const Node* n : ir::walk(x))
            if (ir::is<ir::Call>(n) || ir::is<ir::Assign>(n) || ir::is<ir::New>(n)) return false;
        return true;
    };
    std::set<std::string> gone;
    for (const Node* st : body_list(*ir::get<ir::MethodDecl>(f.tree)))
        if (const auto* l = ir::get<ir::Local>(st); l != nullptr && l->sym && l->init == nullptr && scalar_bytes(l->type) > 0 && !reads.contains(l->sym->name)) {
            auto& made = sets[l->sym->name];
            if (!std::ranges::all_of(made, [&](Node* n) { return quiet(ir::get<ir::Assign>(ir::get<ir::ExprStmt>(n)->expr)->value); })) continue;
            for (Node* n : made) n->kind = ir::Kind(std::in_place_type<ir::Empty>);
            gone.insert(l->sym->name);
        }
    std::erase_if(body_list(*ir::get<ir::MethodDecl>(f.tree)), [&](const Node* st) {
        const auto* l = ir::get<ir::Local>(st);
        return ir::is<ir::Empty>(st) || (l != nullptr && l->sym && gone.contains(l->sym->name));
    });
}

// A constructor or destructor gives nothing back: what the last call left in EAX, kept in a variable nothing reads, is no result
// (`iVar1 = printf("gone\n");` at the end of leaving.cpp's ~Door, WB32's 403cb0).
void Recoverer::drop_results() {
    for (Fn& f : fns_) {
        auto* m = ir::get<ir::MethodDecl>(f.tree);
        if (m == nullptr || (f.role != Role::Ctor && f.role != Role::Dtor)) continue;
        std::map<std::string, std::size_t> named;
        std::map<std::string, std::vector<ir::ExprStmt*>> kept;
        for (Node* n : ir::walk(f.tree)) {
            if (const auto* nm = ir::get<ir::Name>(n); nm != nullptr && nm->sym) ++named[nm->sym->name];
            if (const auto* at = ir::get<ir::AddressOf>(n); at != nullptr && at->sym) ++named[at->sym->name];
            auto* e = ir::get<ir::ExprStmt>(n);
            const auto* a = e != nullptr && e->expr != nullptr ? ir::get<ir::Assign>(e->expr) : nullptr;
            const auto* to = a != nullptr && !a->op ? ir::get<ir::Name>(strip(a->target)) : nullptr;
            if (to == nullptr || !to->sym) continue;
            const Node* value = strip(a->value);
            while (const auto* cs = ir::get<ir::Cast>(value)) value = strip(cs->x);
            if (ir::is<ir::Call>(value)) kept[to->sym->name].push_back(e);
        }
        std::set<std::string> gone;
        for (const Node* st : body_list(*m)) {
            const auto* l = ir::get<ir::Local>(st);
            if (l == nullptr || !l->sym || l->init != nullptr || !kept.contains(l->sym->name) || kept[l->sym->name].size() != named[l->sym->name]) continue;
            for (ir::ExprStmt* e : kept[l->sym->name]) {
                Node* value = ir::get<ir::Assign>(e->expr)->value;
                while (!ir::is<ir::Call>(value)) value = ir::is<ir::Cast>(value) ? ir::get<ir::Cast>(value)->x : const_cast<Node*>(strip(value));
                e->expr = value;
            }
            gone.insert(l->sym->name);
        }
        if (!gone.empty())
            std::erase_if(body_list(*m), [&](const Node* st) {
                const auto* l = ir::get<ir::Local>(st);
                return l != nullptr && l->sym && gone.contains(l->sym->name);
            });
    }
}

// A function that sets only the low part of EAX before it returns gives back a char or a short; so does one that gives back what such a function gave it.
void Recoverer::narrow_results() {
    std::map<Va, TypeP> narrow;
    std::set<const Node*> handed_on;   // (the calls whose value is given back as it is)
    const auto small_call = [&](Node* x, int bytes) -> Node* {
        while (x != nullptr && ir::is<ir::Cast>(x) && scalar_bytes(x->type) == 4) x = ir::get<ir::Cast>(x)->x;
        const auto* c = ir::get<ir::Call>(x);
        const auto to = c != nullptr ? called_by(*c) : std::nullopt;
        const auto it = to ? narrow.find(*to) : narrow.end();
        return it != narrow.end() && scalar_bytes(it->second) == bytes ? x : nullptr;
    };
    for (bool grew = true; grew;) {
        grew = false;
        for (Fn& f : fns_) {
            if (narrow.contains(f.va)) continue;
            auto* m = ir::get<ir::MethodDecl>(f.tree);
            if (m == nullptr || f.synthetic || f.printf || !f.thunk_to.empty() || !m->ret || scalar_bytes(m->ret) != 4 || is_float(m->ret)) continue;
            if (!(f.role == Role::Free && f.name.starts_with("sub_")) && !(f.role == Role::Method && f.member.starts_with("sub_"))) continue;
            for (const int bytes : {1, 2}) {
                std::vector<std::pair<ir::Return*, Node*>> values;
                TypeP type;
                bool fine = true, any = false;
                for (Node* n : ir::walk(f.tree)) {
                    auto* r = ir::get<ir::Return>(n);
                    if (r == nullptr) continue;
                    bool sure = false;
                    Node* low = small_call(r->expr, bytes);
                    if (low != nullptr) {
                        sure = true;
                        if (!type) type = narrow.at(*called_by(*ir::get<ir::Call>(low)));
                    } else {
                        low = low_part(r->expr, bytes, sure);
                    }
                    if (low == nullptr) {
                        fine = false;
                        break;
                    }
                    // (a variable it was kept in, as small as that)
                    const auto* nm = ir::get<ir::Name>(low);
                    if (nm != nullptr && nm->sym && nm->sym->name.starts_with("result")) sure = true;
                    any = any || sure;
                    if (!type && !ir::is<ir::Lit>(low) && !ir::is<ir::Call>(low)) type = low->type;
                    values.emplace_back(r, low);
                }
                if (!fine || !any) continue;
                if (!type) type = ir::class_type(bytes == 1 ? "uint1" : "uint2");
                for (const auto& [r, low] : values) {
                    if (small_call(low, bytes) == low) low->type = narrow.at(*called_by(*ir::get<ir::Call>(low))), handed_on.insert(low);
                    r->expr = ir::is<ir::Lit>(low) || *low->type == *type ? low : mk_.cast(low, type);
                }
                narrow[f.va] = m->ret = type;
                drop_unread(f);
                grew = true;
                break;
            }
        }
    }
    // (what takes such a value still takes a whole number)
    for (Fn& f : fns_) {
        if (narrow.empty()) break;
        std::set<const Node*> alone;
        std::vector<std::pair<Node*, TypeP>> calls;
        for (Node* n : ir::walk(f.tree)) {
            if (const auto* e = ir::get<ir::ExprStmt>(n)) alone.insert(e->expr);
            if (const auto* c = ir::get<ir::Call>(n))
                if (const auto to = called_by(*c); to && narrow.contains(*to)) calls.emplace_back(n, narrow.at(*to));
        }
        for (const auto& [n, small] : calls) {
            if (alone.contains(n) || handed_on.contains(n)) continue;
            Node* call = mk_.make(std::move(*ir::get<ir::Call>(n)), small);
            ir::Cast whole;
            whole.x = call;
            n->kind = ir::Kind(std::move(whole));
        }
    }
    if (env::get("CB_CPP_L2_TRACE").has_value()) std::fprintf(stderr, "cpp_l2: %zu functions give back a char or a short\n", narrow.size());
}

// `r = f(); return r;` of code built without optimisation: the variable is the source's, and has its place in the frame.
void Recoverer::returned_variables() {
    std::size_t made = 0;
    for (Fn& f : fns_) {
        auto* m = ir::get<ir::MethodDecl>(f.tree);
        if (m == nullptr || f.synthetic || f.printf || !f.thunk_to.empty() || f.returned.empty() || f.eh_info != 0 || !m->ret || std::holds_alternative<ir::VoidType>(m->ret->body)) continue;
        std::vector<Node*> returns;
        for (Node* n : ir::walk(f.tree))
            if (ir::is<ir::Return>(n)) returns.push_back(n);
        if (returns.size() != f.returned.size()) continue;
        struct Kept {
            ir::SymP variable;
            Node* value = nullptr;
            TypeP type;
        };
        std::map<const Node*, Kept> kept;
        for (std::size_t k = 0; k < returns.size(); ++k) {
            const auto& code = f.returned[k];
            Node* x = ir::get<ir::Return>(returns[k])->expr;
            TypeP type = x == nullptr ? TypeP{} : x->type ? x->type : m->ret;
            if (code.kept && code.bytes < 4) {
                bool sure = false;
                Node* low = low_part(x, code.bytes, sure);
                x = low != nullptr || x == nullptr ? low : mk_.cast(x, ir::class_type(code.bytes == 1 ? "uint1" : "uint2"));   // (the code gives back no more of it)
                type = x != nullptr ? x->type : TypeP{};
            }
            const Node* inner = x;
            while (inner != nullptr && ir::is<ir::Cast>(inner)) inner = ir::get<ir::Cast>(inner)->x;
            const bool fine = code.kept && inner != nullptr && type && !is_float(type) && !ir::is<ir::Lit>(inner) && !ir::is<ir::Name>(inner) &&
                              (code.bytes == 4 ? scalar_bytes(type) == 4 || ptr_of(type) != nullptr : scalar_bytes(type) == code.bytes);
            if (fine) kept[returns[k]] = {ir::make_sym(ir::SymKind::Local, returns.size() == 1 ? "result" : "result" + std::to_string(k + 1), std::nullopt, false, type), x, type};
        }
        if (kept.empty()) continue;
        std::function<void(std::vector<Node*>&)> write = [&](std::vector<Node*>& list) {
            for (std::size_t j = 0; j < list.size(); ++j) {
                Node* st = list[j];
                const auto body_of = [&](ir::Suite& suite) {
                    std::vector<Node*> inner = ir::statements(suite);
                    write(inner);
                    suite = std::move(inner);
                };
                if (const auto it = kept.find(st); it != kept.end()) {
                    Kept& k = it->second;
                    ir::Assign set;
                    set.target = mk_.name(k.variable, k.type);
                    set.value = k.value;
                    ir::get<ir::Return>(st)->expr = mk_.name(k.variable, k.type);
                    Node* kept_as = mk_.make(ir::ExprStmt{mk_.make(std::move(set), k.type)});
                    kept_as->origin = std::move(st->origin);
                    st->origin = nullptr;
                    list.insert(list.begin() + static_cast<std::ptrdiff_t>(j++), kept_as);
                    k.value = nullptr;   // (written)
                    continue;
                }
                if (auto* i = ir::get<ir::If>(st)) body_of(i->then), body_of(i->orelse);
                if (auto* b = ir::get<ir::Block>(st)) write(b->stmts);
                if (auto* w = ir::get<ir::While>(st)) body_of(w->body);
                if (auto* d = ir::get<ir::DoWhile>(st)) body_of(d->body);
                if (auto* fr = ir::get<ir::For>(st)) body_of(fr->body);
                if (auto* l = ir::get<ir::Labeled>(st)) body_of(l->body);
                if (auto* sw = ir::get<ir::Switch>(st))
                    for (Node* c : sw->cases)
                        if (auto* cs = ir::get<ir::Case>(c)) write(cs->body);
            }
        };
        auto& body = body_list(*m);
        write(body);
        std::size_t top = 0;
        while (top < body.size() && ir::is<ir::Local>(body[top])) ++top;
        for (std::size_t k = 0; k < returns.size(); ++k) {
            const auto it = kept.find(returns[k]);
            if (it == kept.end() || it->second.value != nullptr) continue;   // (in a try: left as it was)
            ir::Local l;
            l.sym = it->second.variable;
            l.type = it->second.type;
            if (f.returned[k].first) l.init = mk_.lit(*f.returned[k].first, it->second.type);
            body.insert(body.begin() + static_cast<std::ptrdiff_t>(top++), mk_.make(std::move(l)));
            ++made;
        }
    }
    if (env::get("CB_CPP_L2_TRACE").has_value()) std::fprintf(stderr, "cpp_l2: %zu values were in a variable before they were given back\n", made);
}

// A parameter that is given the address of an object in a frame is a pointer to its class, and the object is given to it as that: a compiler of the time
// keeps the address of an object in a register where it is used as a number, and works it out each time where it is not.
void Recoverer::object_parameters() {
    const auto bare = [](const Node* x) {
        x = strip(x);
        while (const auto* cs = ir::get<ir::Cast>(x)) x = strip(cs->x);
        return x;
    };
    std::map<std::string, std::size_t> by_cpp;
    for (std::size_t i = 0; i < classes_.size(); ++i) by_cpp[classes_[i].cpp] = i;
    const auto object_of_class = [&](const Node* arg) -> std::optional<std::size_t> {
        const auto* u = ir::get<ir::Unary>(bare(arg));
        const auto* nm = u != nullptr && u->op == "&" ? ir::get<ir::Name>(strip(u->x)) : nullptr;
        if (nm == nullptr || !nm->sym || !nm->sym->name.starts_with("object_") || !nm->sym->type) return std::nullopt;
        const auto* of = std::get_if<ir::ClassType>(&nm->sym->type->body);
        const auto k = of != nullptr ? by_cpp.find(of->name) : by_cpp.end();
        return k == by_cpp.end() ? std::nullopt : std::optional(k->second);
    };
    const auto called = [&](const ir::Call& c) -> Fn* {
        const auto to = called_by(c);
        const auto it = to ? fn_at_.find(*to) : fn_at_.end();
        if (it == fn_at_.end()) return nullptr;
        Fn& g = fns_[it->second];
        const auto* m = ir::get<ir::MethodDecl>(g.tree);
        if (m == nullptr || g.printf || g.synthetic || !g.thunk_to.empty() || (g.role != Role::Free && g.role != Role::Method) || m->params.size() != c.args.size()) return nullptr;
        return &g;
    };
    std::map<std::pair<Va, std::size_t>, std::set<std::size_t>> given;
    for (const Fn& f : fns_)
        for (const Node* n : ir::walk(f.tree))
            if (const auto* c = ir::get<ir::Call>(n))
                if (const Fn* g = called(*c))
                    for (std::size_t k = 0; k < c->args.size(); ++k)
                        if (const auto cls = object_of_class(c->args[k])) given[{g->va, k}].insert(*cls);
    std::set<std::pair<Va, std::size_t>> typed;
    for (const auto& [at, classes] : given) {
        Fn& g = fns_[fn_at_.at(at.first)];
        const auto* p = ir::get<ir::Param>(ir::get<ir::MethodDecl>(g.tree)->params[at.second]);
        if (classes.size() != 1 || p == nullptr || !p->type || (scalar_bytes(p->type) != pointer_ && ptr_of(p->type) == nullptr) || is_float(p->type)) continue;
        if (takes_as(g, at.second, class_ptr(*classes.begin()))) typed.insert(at);
    }
    for (Fn& f : fns_)
        for (Node* n : ir::walk(f.tree))
            if (auto* c = ir::get<ir::Call>(n))
                if (const Fn* g = called(*c))
                    for (std::size_t k = 0; k < c->args.size(); ++k)
                        if (typed.contains({g->va, k}) && object_of_class(c->args[k])) c->args[k] = const_cast<Node*>(bare(c->args[k]));
    if (env::get("CB_CPP_L2_TRACE").has_value()) std::fprintf(stderr, "cpp_l2: %zu parameters are given objects of a class\n", typed.size());
}

void Recoverer::fold_values() {
    if (pointer_ != 4) return;
    std::size_t made = 0;
    for (Fn& f : fns_) {
        if (ir::get<ir::MethodDecl>(f.tree) == nullptr || f.printf || f.synthetic || !f.thunk_to.empty()) continue;
        if (f.role != Role::Free && f.role != Role::Method && f.role != Role::Virtual) continue;   // (what a constructor or a destructor returns is dropped, with the call in it)
        if (of_the_time_) narrow_locals(f);
        made += ValueFolder(*this, f).run();
    }
    if (env::get("CB_CPP_L2_TRACE").has_value()) std::fprintf(stderr, "cpp_l2: %zu values kept in a register are written where they are used\n", made);
}

// A function made `void`: a call it gave back is still made.
void Recoverer::give_nothing(Fn& f) {
    auto* m = ir::get<ir::MethodDecl>(f.tree);
    std::function<void(std::vector<Node*>&)> drop = [&](std::vector<Node*>& list) {   // (a call given back is made, and the function left)
        for (std::size_t j = 0; j < list.size(); ++j) {
            Node* st = list[j];
            const auto body_of = [&](ir::Suite& suite) {
                std::vector<Node*> inner = ir::statements(suite);
                drop(inner);
                suite = std::move(inner);
            };
            if (auto* r = ir::get<ir::Return>(st); r != nullptr && r->expr != nullptr) {
                Node* x = r->expr;
                while (const auto* cs = ir::get<ir::Cast>(x)) x = cs->x;
                r->expr = nullptr;
                if (ir::is<ir::Call>(x)) {
                    Node* alone = mk_.make(ir::ExprStmt{x});
                    alone->origin = st->origin;
                    list.insert(list.begin() + static_cast<std::ptrdiff_t>(j++), alone);
                }
            }
            if (auto* i = ir::get<ir::If>(st)) body_of(i->then), body_of(i->orelse);
            if (auto* b = ir::get<ir::Block>(st)) drop(b->stmts);
            if (auto* w = ir::get<ir::While>(st)) body_of(w->body);
            if (auto* d = ir::get<ir::DoWhile>(st)) body_of(d->body);
            if (auto* fr = ir::get<ir::For>(st)) body_of(fr->body);
            if (auto* l = ir::get<ir::Labeled>(st)) body_of(l->body);
            if (auto* sw = ir::get<ir::Switch>(st))
                for (Node* c : sw->cases)
                    if (auto* cs = ir::get<ir::Case>(c)) drop(cs->body);
        }
    };
    drop(body_list(*m));
    for (Node* n : ir::walk(f.tree))
        if (auto* r = ir::get<ir::Return>(n)) r->expr = nullptr;   // (in a try or a catch)
    auto& body = body_list(*m);
    Node* reads = nullptr;   // (its declaration stays where something else still uses it)
    if (std::ranges::any_of(ir::walk(f.tree), [](const Node* n) { return is_name(n, "in_EAX"); }))
        for (Node* st : body)
            if (const auto* l = ir::get<ir::Local>(st); l != nullptr && l->sym && l->sym->name == "in_EAX") reads = st;
    std::erase_if(body, [](const Node* st) { const auto* l = ir::get<ir::Local>(st); return l != nullptr && l->sym && l->sym->name == "in_EAX"; });
    if (reads) body.insert(body.begin(), reads);
    if (!body.empty() && ir::is<ir::Return>(body.back())) body.pop_back();
    m->ret = ir::void_type();
}

// What the functions' own instructions say that their trees do not.
void Recoverer::read_code() {
    if (pointer_ != 4) return;
    // A function with a catch saves EBX, ESI and EDI whatever it uses, optimised or not, so that does not tell that it was built without optimisation: one that
    // puts something in EAX on its way out, which nothing there reads, gives that back (handlers.cpp's Door::open: `mov eax, [ebp - 14h]`, the chain restored, ret 4).
    const auto leaves_a_value = [](const analyze::Function& code) {
        for (std::size_t r = 0; r < code.insns.size(); ++r) {
            if (code.insns[r].flow != analyze::Flow::Return) continue;
            for (std::size_t k = r; k > 0 && code.insns[k - 1].addr + code.insns[k - 1].size == code.insns[k].addr && code.insns[k - 1].flow == analyze::Flow::None; --k) {
                if (code.insns[k - 1].reads.contains("eax")) break;
                if (code.insns[k - 1].writes.contains("eax")) return true;
            }
        }
        return false;
    };
    if (in_.import_slots != nullptr)
        for (const auto& [slot, name] : *in_.import_slots) slot_of_.emplace(name, slot);
    for (const Fn& f : fns_)
        if (f.role == Role::Method) method_at_[{classes_[f.cls].cpp, f.member}] = f.va;
    if (in_.image == nullptr || in_.classes86 == nullptr) return;
    try {
        analyze::ImageSpec spec = analyze::image::pe_spec(*in_.image);
        std::set<analyze::Va> starts;
        for (const Fn& f : fns_)
            if (!f.synthetic) starts.insert(static_cast<analyze::Va>(f.va));
        spec.functions.clear();
        for (auto it = starts.begin(); it != starts.end(); ++it) {
            const auto next = std::next(it);
            for (const analyze::Span& s : spec.spans)
                if (s.executable && *it >= s.va && *it < s.va + static_cast<analyze::Va>(s.data.size()))
                    spec.functions.emplace_back(*it, std::min(next != starts.end() ? *next : s.va + static_cast<analyze::Va>(s.data.size()), s.va + static_cast<analyze::Va>(s.data.size())));
        }
        analyze::Image image(std::move(spec));
        image.span_cxx_functions();
        image.span_try_functions();
        for (Fn& f : fns_) {
            if (f.synthetic || !image.is_function(static_cast<analyze::Va>(f.va))) continue;
            const analyze::Function& code = image.function(static_cast<analyze::Va>(f.va));
            f.shows_nothing = analyze::conventions::gives_nothing_back(code) && !(in_.catches != nullptr && in_.catches->frames.contains(f.va) && leaves_a_value(code));
            f.pushed_after = analyze::conventions::pushes_after_calls(code);
            f.returned = analyze::conventions::returned_variables(code);
            f.kept_after = analyze::conventions::kept_after_calls(code);
            f.frame_puts = analyze::conventions::frame_stores(code);
            f.held = analyze::conventions::held_results(code);
            f.pairs = analyze::conventions::pairs_handed_on(code);
            f.choice = analyze::conventions::returned_choice(code);
            f.inlined = analyze::conventions::inlined_ends(code);
            f.removes = analyze::conventions::removed_on_return(code);
            f.shows_something = analyze::conventions::gives_something_back(code);
            f.gotos = analyze::conventions::gotos(image, code);
            f.above_zero = analyze::conventions::above_zero(code);
        }
    } catch (const Error&) {   // (a program the analysis does not read: its callers say it)
    }
}

// What a call calls: a function of the program or an import, by its address or its slot's.
std::optional<Va> Recoverer::called_by(const ir::Call& c) const {
    if (c.sym && c.sym->kind == ir::SymKind::Method) {
        const auto it = method_at_.find({c.sym->owner.value_or(""), c.sym->name});
        return it == method_at_.end() || c.form != ir::CallForm::Direct ? std::nullopt : std::optional(it->second);
    }
    if (c.target == nullptr) return std::nullopt;
    if (const auto va = callee(c.target)) return va;
    const Node* t = strip(c.target);
    while (const auto* cs = ir::get<ir::Cast>(t)) t = strip(cs->x);
    const auto* nm = ir::get<ir::Name>(t);
    const auto it = nm != nullptr && nm->sym ? slot_of_.find(nm->sym->name) : slot_of_.end();
    return it == slot_of_.end() ? std::nullopt : std::optional(it->second);
}

// The statements `v = f();` of a function (`is`: the calls that matter) after which `v` is read by nothing, or by `return v;` alone.
std::vector<Recoverer::Leftover> Recoverer::leftovers(const Fn& f, const std::function<bool(const Node*)>& is) const {
    std::vector<Leftover> out;
    auto* m = ir::get<ir::MethodDecl>(f.tree);
    if (m == nullptr || f.synthetic) return out;
    std::set<std::string> plain;   // the variables that are registers alone
    for (const Node* n : ir::walk(f.tree)) {
        if (ir::is<ir::Goto>(n) || ir::is<ir::Labeled>(n)) return out;   // (what comes after is not what stands after)
        if (const auto* l = ir::get<ir::Local>(n); l != nullptr && l->sym && l->init == nullptr && l->sym->name.find("Stack") == std::string::npos) plain.insert(l->sym->name);
    }
    for (const Node* n : ir::walk(f.tree))
        if (const auto* u = ir::get<ir::Unary>(n); u != nullptr && u->op == "&")
            if (const auto* nm = ir::get<ir::Name>(strip(u->x)); nm != nullptr && nm->sym) plain.erase(nm->sym->name);
    const auto bare = [](const Node* x) {
        x = strip(x);
        while (const auto* cs = ir::get<ir::Cast>(x)) x = strip(cs->x);
        return x;
    };
    // what a statement set, `v = ..;`
    const auto set_by = [&](const Node* st) -> const ir::Assign* {
        const auto* e = ir::get<ir::ExprStmt>(st);
        const auto* a = e != nullptr ? ir::get<ir::Assign>(strip(e->expr)) : nullptr;
        return a != nullptr && !a->op && ir::is<ir::Name>(strip(a->target)) ? a : nullptr;
    };
    struct Above {
        const std::vector<Node*>* list;
        std::size_t at;
        bool again;   // the statement there runs its parts more than once, or not in their order
    };
    std::vector<Above> above;
    // whether `v` is read in a tree other than by `return v;`
    const auto reads = [&](Node* st, const std::string& v, bool& returned) {
        std::set<const Node*> apart;
        for (const Node* n : ir::walk(st)) {
            if (const auto* r = ir::get<ir::Return>(n); r != nullptr && r->expr != nullptr && is_name(bare(r->expr), v)) apart.insert(bare(r->expr)), returned = true;
            if (const auto* a = ir::get<ir::Assign>(n); a != nullptr && !a->op && is_name(strip(a->target), v)) apart.insert(strip(a->target));
        }
        for (const Node* n : ir::walk(st))
            if (const auto* nm = ir::get<ir::Name>(n); nm != nullptr && nm->sym && nm->sym->name == v && !apart.contains(n)) return true;
        return false;
    };
    std::function<void(const std::vector<Node*>&)> look = [&](const std::vector<Node*>& list) {
        for (std::size_t k = 0; k < list.size(); ++k) {
            Node* st = list[k];
            if (const auto* a = set_by(st); a != nullptr && is(bare(a->value))) {
                const std::string v = ir::get<ir::Name>(strip(a->target))->sym ? ir::get<ir::Name>(strip(a->target))->sym->name : std::string();
                bool fine = plain.contains(v), returned = false, over = false, within = true;   // (within: the list it is in itself)
                above.push_back({&list, k, false});
                for (std::size_t up = above.size(); fine && !over && up-- > 0;) {
                    const Above& w = above[up];
                    if (!within && w.again && reads((*w.list)[w.at], v, returned)) fine = false;
                    within = false;
                    for (std::size_t j = w.at + 1; fine && !over && j < w.list->size(); ++j) {
                        Node* next = (*w.list)[j];
                        if (reads(next, v, returned)) fine = false;
                        const auto* again = set_by(next);
                        // (given another value, or left: what comes after that is not reached by this one. In a loop a `break` may have gone round it)
                        over = ir::is<ir::Return>(next) || (again != nullptr && is_name(strip(again->target), v) && std::ranges::none_of(above, [](const Above& x) { return x.again; }));
                    }
                }
                above.pop_back();
                if (fine) out.push_back({st, const_cast<Node*>(bare(a->value)), returned});
            }
            const auto inside = [&](const ir::Suite& suite, bool again) {
                const std::vector<Node*> inner = ir::statements(suite);
                above.push_back({&list, k, again});
                look(inner);
                above.pop_back();
            };
            if (const auto* i = ir::get<ir::If>(st)) inside(i->then, false), inside(i->orelse, false);
            else if (const auto* b = ir::get<ir::Block>(st)) inside(ir::Suite(b->stmts), false);
            else if (const auto* w = ir::get<ir::While>(st)) inside(w->body, true);
            else if (const auto* d = ir::get<ir::DoWhile>(st)) inside(d->body, true);
            else if (const auto* fr = ir::get<ir::For>(st)) inside(fr->body, true);
            else if (const auto* sw = ir::get<ir::Switch>(st)) {
                for (const Node* c : sw->cases)
                    if (const auto* cs = ir::get<ir::Case>(c)) inside(ir::Suite(cs->body), true);
            }
        }
    };
    look(body_list(*m));
    return out;
}

// A 32-bit function whose every return gives back EAX as it found it (`return in_EAX`) gives nothing back, where no call takes a value from it: `void`.
void Recoverer::return_nothing() {
    if (pointer_ != 4) return;
    const auto bare = [](const Node* x) {
        x = strip(x);
        while (const auto* cs = ir::get<ir::Cast>(x)) x = strip(cs->x);
        return x;
    };
    // what the functions' own code says
    std::set<Va> shown;
    for (const Fn& f : fns_)
        if (f.shows_nothing) shown.insert(f.va);
    std::set<Va> none;   // (those found so far: what a call of one leaves is nothing either)
    const auto left_by = [&](const Node* x) {
        const auto* c = ir::get<ir::Call>(x);
        const auto to = c != nullptr && c->target != nullptr ? callee(c->target) : std::nullopt;
        return to && none.contains(*to);
    };
    const auto nothing = [&](const Fn& f) {
        const auto* m = ir::get<ir::MethodDecl>(f.tree);
        if (m == nullptr || f.printf || f.synthetic || !f.thunk_to.empty()) return false;
        if (f.role != Role::Free && f.role != Role::Method && f.role != Role::Virtual) return false;
        if (shown.contains(f.va) && m->ret && !std::holds_alternative<ir::VoidType>(m->ret->body)) return true;
        std::set<std::string> never;   // (the variables nothing gives a value)
        for (const Node* n : ir::walk(f.tree))
            if (const auto* l = ir::get<ir::Local>(n); l != nullptr && l->sym && l->init == nullptr && l->sym->name.find("Stack") == std::string::npos) never.insert(l->sym->name);
        for (const Node* n : ir::walk(f.tree)) {
            const auto* a = ir::get<ir::Assign>(n);
            const auto* u = ir::get<ir::Unary>(n);
            const Node* to = a != nullptr ? a->target : u != nullptr && (u->op == "&" || u->op == "++" || u->op == "--") ? u->x : nullptr;
            if (const auto* nm = to != nullptr ? ir::get<ir::Name>(bare(to)) : nullptr; nm != nullptr && nm->sym) never.erase(nm->sym->name);
        }
        const auto given_none = [&](const Node* x) { const auto* nm = ir::get<ir::Name>(x); return nm != nullptr && nm->sym && never.contains(nm->sym->name); };
        std::size_t returned = 0, named = 0, others = 0, untouched = 0;
        for (const Node* n : ir::walk(f.tree)) {
            if (is_name(n, "in_EAX")) ++named;
            if (const auto* l = ir::get<ir::Local>(n); l != nullptr && l->sym && l->sym->name == "in_EAX" && l->init != nullptr) ++others;
            if (const auto* r = ir::get<ir::Return>(n); r != nullptr && r->expr != nullptr) {
                if (is_name(bare(r->expr), "in_EAX")) ++returned, ++untouched;
                else if (left_by(bare(r->expr)) || given_none(bare(r->expr))) ++returned;
                else ++others;
            }
        }
        return returned > 0 && named == untouched && others == 0;
    };
    for (bool grew = true; grew;) {
        grew = false;
        for (const Fn& f : fns_)
            if (!none.contains(f.va) && nothing(f)) none.insert(f.va), grew = true;
    }
    // (one implementation that gives nothing back says it of the slot: the others give back what the last call left, unless one gives a value of its own)
    const auto only_calls = [&](const Fn& f) {
        for (const Node* n : ir::walk(f.tree))
            if (const auto* r = ir::get<ir::Return>(n); r != nullptr && r->expr != nullptr && !is_name(bare(r->expr), "in_EAX") && !ir::is<ir::Call>(bare(r->expr))) return false;
        return true;
    };
    const auto slot_of = [&](const Fn& f) { return f.role == Role::Virtual && ir::get<ir::MethodDecl>(f.tree) != nullptr ? std::optional(decl_of(f).family) : std::nullopt; };
    std::set<std::pair<std::size_t, std::size_t>> empty, worth;
    for (const Fn& f : fns_)
        if (const auto slot = slot_of(f)) {
            if (none.contains(f.va)) empty.insert(*slot);
            else if (!only_calls(f)) worth.insert(*slot);
        }
    const auto of_empty_slot = [&](const Fn& f) { const auto slot = slot_of(f); return slot && empty.contains(*slot) && !worth.contains(*slot); };
    const auto plain_returns = [&](const Fn& f) {   // (no call given back inside a try or a catch: it would have to stay a statement there)
        for (const Node* n : ir::walk(f.tree))
            if (const auto* t = ir::get<ir::Try>(n); t != nullptr)
                for (const Node* x : ir::walk(const_cast<Node*>(n)))
                    if (const auto* r = ir::get<ir::Return>(x); r != nullptr && r->expr != nullptr && ir::is<ir::Call>(bare(r->expr))) return false;
        return true;
    };
    // the calls of such functions whose "value" the tree keeps in a variable that from there on nothing reads, or a return alone: what the register was left with
    std::map<Va, std::vector<Leftover>> left_of;
    for (const Fn& f : fns_)
        left_of.emplace(f.va, leftovers(f, [&](const Node* x) { return left_by(x); }));
    std::set<Va> valued;   // (a call of it, or its address, is a value somewhere)
    for (const Fn& f : fns_) {
        std::set<const Node*> alone, called;
        for (const Leftover& l : left_of[f.va]) alone.insert(l.call);
        for (const Node* n : ir::walk(f.tree))
            if (const auto* e = ir::get<ir::ExprStmt>(n)) alone.insert(bare(e->expr));
            else if (const auto* r = ir::get<ir::Return>(n); r != nullptr && r->expr != nullptr && (none.contains(f.va) || of_empty_slot(f))) alone.insert(bare(r->expr));
        for (const Node* n : ir::walk(f.tree))
            if (const auto* c = ir::get<ir::Call>(n); c != nullptr && c->target != nullptr && alone.contains(n)) called.insert(strip(c->target));
        for (const Node* n : ir::walk(f.tree))
            if (ir::is<ir::Name>(n) && !called.contains(n))
                if (const auto to = callee(n)) valued.insert(*to);
    }
    std::set<std::pair<std::size_t, std::size_t>> gives;   // (the virtual functions one of whose implementations gives a value back)
    for (const Fn& f : fns_)
        if (const auto* m = ir::get<ir::MethodDecl>(f.tree); f.role == Role::Virtual && m != nullptr && m->ret && !std::holds_alternative<ir::VoidType>(m->ret->body) && (valued.contains(f.va) || !(none.contains(f.va) || of_empty_slot(f))))
            gives.insert(decl_of(f).family);
    // (one that gives back what another left is void only where that other is)
    std::set<Va> gone;
    for (const Fn& f : fns_)
        if (!valued.contains(f.va) && (none.contains(f.va) || of_empty_slot(f)) && !(f.role == Role::Virtual && gives.contains(decl_of(f).family)) && plain_returns(f)) gone.insert(f.va);
    for (bool less = true; less;) {
        less = false;
        for (const Fn& f : fns_) {
            if (gone.contains(f.va)) continue;
            for (const Leftover& l : left_of[f.va])   // (given back by one that stays with its value)
                if (const auto to = callee(ir::get<ir::Call>(l.call)->target); l.returned && to && gone.contains(*to)) {
                    const auto slot = slot_of(fns_[fn_at_.at(*to)]);
                    for (const Fn& g : fns_)
                        if (g.va == *to || (slot && slot_of(g) == slot)) gone.erase(g.va);
                    less = true;
                }
            for (const Node* n : ir::walk(f.tree))   // (this one stays with its value: so do its slot's others, those whose value it gives back, and theirs)
                if (const auto* r = ir::get<ir::Return>(n); r != nullptr && r->expr != nullptr) {
                    if (const auto slot = slot_of(f))
                        for (const Fn& g : fns_)
                            if (slot_of(g) == slot && gone.erase(g.va) > 0) less = true;
                    if (const auto* c = ir::get<ir::Call>(bare(r->expr)); c != nullptr && c->target != nullptr)
                        if (const auto to = callee(c->target); to && gone.contains(*to)) {
                            const auto slot = slot_of(fns_[fn_at_.at(*to)]);
                            for (const Fn& g : fns_)
                                if (g.va == *to || (slot && slot_of(g) == slot)) gone.erase(g.va);
                            less = true;
                        }
                }
        }
    }
    for (Fn& f : fns_)
        for (const Leftover& l : left_of[f.va])
            if (const auto to = callee(ir::get<ir::Call>(l.call)->target); to && gone.contains(*to)) ir::get<ir::ExprStmt>(l.st)->expr = l.call;
    std::size_t made = 0;
    for (Fn& f : fns_) {
        if (!gone.contains(f.va)) continue;
        give_nothing(f);
        ++made;
    }
    if (env::get("CB_CPP_L2_TRACE").has_value()) std::fprintf(stderr, "cpp_l2: %zu functions give nothing back\n", made);
}

// A 32-bit function called by name, whose value no call takes and which gives back what a register was left with (a variable it used for something else, or
// what a call left), gives nothing back. (One that gives back a constant or a member does give it, whoever takes it; one the program's data points to is
// called by others.)
void Recoverer::return_leftovers() {
    if (pointer_ != 4 || in_.image == nullptr) return;
    const auto bare = [](const Node* x) {
        x = strip(x);
        while (const auto* cs = ir::get<ir::Cast>(x)) x = strip(cs->x);
        return x;
    };
    std::set<Va> pointed;
    for (const formats::pe::Section& sec : in_.image->sections()) {
        if (sec.is_code()) continue;
        const ByteView d = in_.image->section_data(sec);
        for (std::size_t i = 0; i + 4 <= d.size(); i += 4) {
            const Va v = static_cast<Va>(static_cast<std::uint32_t>(d[i]) | static_cast<std::uint32_t>(d[i + 1]) << 8 | static_cast<std::uint32_t>(d[i + 2]) << 16 | static_cast<std::uint32_t>(d[i + 3]) << 24);
            if (fn_at_.contains(v)) pointed.insert(v);
        }
    }
    std::set<Va> could, own;   // (own: gives back a variable's value; the others only what a call left)
    for (const Fn& f : fns_) {
        const auto* m = ir::get<ir::MethodDecl>(f.tree);
        if (m == nullptr || f.printf || f.synthetic || !f.thunk_to.empty() || (f.role != Role::Free && f.role != Role::Method) || !f.name.starts_with("sub_") || pointed.contains(f.va)) continue;
        if (f.shows_something) continue;   // (it is given back, if nobody takes it -- WB32's 43a090, `return SendMessage(..);`)
        if (!m->ret || std::holds_alternative<ir::VoidType>(m->ret->body)) continue;
        std::set<std::string> registers;
        for (const Node* n : ir::walk(f.tree))
            if (const auto* l = ir::get<ir::Local>(n); l != nullptr && l->sym && l->init == nullptr && l->sym->name.find("Stack") == std::string::npos) registers.insert(l->sym->name);
        bool only = true, variable = false, any = false;
        for (const Node* n : ir::walk(f.tree)) {
            if (ir::is<ir::Try>(n)) only = false;
            const auto* r = ir::get<ir::Return>(n);
            if (r == nullptr || r->expr == nullptr) continue;
            any = true;
            const Node* x = bare(r->expr);
            if (const auto* nm = ir::get<ir::Name>(x); nm != nullptr && nm->sym && registers.contains(nm->sym->name)) variable = true;
            else if (!ir::is<ir::Call>(x)) only = false;
        }
        if (!any || !only) continue;
        could.insert(f.va);
        if (variable) own.insert(f.va);
    }
    std::set<Va> called;
    for (bool less = true; less;) {
        less = false;
        called.clear();
        std::set<Va> valued;
        for (const Fn& f : fns_) {
            std::set<const Node*> alone, targets;
            for (const Node* n : ir::walk(f.tree)) {
                if (const auto* e = ir::get<ir::ExprStmt>(n)) alone.insert(bare(e->expr));
                if (const auto* r = ir::get<ir::Return>(n); r != nullptr && r->expr != nullptr && could.contains(f.va)) alone.insert(bare(r->expr));
            }
            for (const Node* n : ir::walk(f.tree))
                if (const auto* c = ir::get<ir::Call>(n); c != nullptr && c->target != nullptr && alone.contains(n)) targets.insert(strip(c->target));
            for (const Node* n : ir::walk(f.tree))
                if (ir::is<ir::Name>(n))
                    if (const auto to = callee(n)) (targets.contains(n) ? called : valued).insert(*to);
        }
        for (const Va v : valued) less = could.erase(v) > 0 || less;
    }
    // the ones that give back a variable, and those that give back what such a one left
    std::set<Va> gone;
    for (const Va v : own)
        if (could.contains(v) && called.contains(v)) gone.insert(v);
    for (bool more = true; more;) {
        more = false;
        for (const Fn& f : fns_) {
            if (gone.contains(f.va) || !could.contains(f.va)) continue;
            for (const Node* n : ir::walk(f.tree))
                if (const auto* r = ir::get<ir::Return>(n); r != nullptr && r->expr != nullptr)
                    if (const auto* c = ir::get<ir::Call>(bare(r->expr)); c != nullptr && c->target != nullptr)
                        if (const auto to = callee(c->target); to && gone.contains(*to)) more = gone.insert(f.va).second || more;
        }
    }
    for (Fn& f : fns_)
        if (gone.contains(f.va)) give_nothing(f);
    if (env::get("CB_CPP_L2_TRACE").has_value()) std::fprintf(stderr, "cpp_l2: %zu functions give back a leftover nobody takes\n", gone.size());
}

Recovered Recoverer::assemble() {
    Recovered out;
    sizes_.clear();   // (before anything is written shorter)
    for (const Fn& f : fns_) sizes_[f.va] = ir::walk(f.tree).size();
    read_code();
    if (of_the_time_) {
        std::size_t records = 0;
        for (Fn& f : fns_)
            if (ir::get<ir::MethodDecl>(f.tree) != nullptr && !f.synthetic) records += system_records(f) + join_records(f);
        if (env::get("CB_CPP_L2_TRACE").has_value()) std::fprintf(stderr, "cpp_l2: %zu records on the stack put together\n", records);
    }
    fold_values();
    return_nothing();
    return_leftovers();
    fold_values();   // (what was only given back is not read any more)
    // ---- signatures: one per virtual slot family
    struct Sig {
        TypeP ret;
        std::vector<TypeP> params;
        bool all_void = true, any = false;
    };
    std::map<std::pair<std::size_t, std::size_t>, Sig> sigs;
    {
        std::map<std::pair<std::size_t, std::size_t>, std::vector<const Fn*>> impls;
        for (Fn& f : fns_) {
            if (pointer_ == 4 && f.role != Role::Free) f.ecx_object = object_in_ecx(f.tree);
            if (pointer_ == 4 && f.role == Role::Virtual && !f.ecx_object && first_is_a_number(f)) f.ecx_object = true;
            if (f.role == Role::Virtual) impls[decl_of(f).family].push_back(&f);
        }
        for (auto& [family, v] : impls) {
            Sig sg;
            std::vector<TypeP> rets;
            std::size_t n = 0;
            for (const Fn* f : v) n = std::max(n, ir::get<ir::MethodDecl>(f->tree)->params.size() + (f->ecx_object ? 1 : 0));
            std::vector<std::vector<TypeP>> ps(n > 0 ? n - 1 : 0);
            for (const Fn* f : v) {
                const auto* m = ir::get<ir::MethodDecl>(f->tree);
                sg.any = true;
                const bool is_void = !m->ret || std::holds_alternative<ir::VoidType>(m->ret->body);
                if (!is_void) {
                    sg.all_void = false;
                    rets.push_back(m->ret);
                }
                const std::size_t first = f->ecx_object ? 0 : 1;
                for (std::size_t i = first; i < m->params.size(); ++i) ps[i - first].push_back(ir::get<ir::Param>(m->params[i])->type);
            }
            sg.ret = sg.all_void ? ir::void_type() : family_type(rets, pointer_);
            for (const auto& p : ps) sg.params.push_back(family_type(p, pointer_));
            sigs[family] = std::move(sg);
        }
    }

    if (env::get("CB_CPP_L2_TRACE").has_value())
        for (const Fn& f : fns_)
            std::fprintf(stderr, "cpp_l2: %s va=%llx role=%d cls=%s stores=%zu printf=%d\n", f.name.c_str(), static_cast<unsigned long long>(f.va), static_cast<int>(f.role),
                         f.role == Role::Free || f.cls >= classes_.size() ? "-" : classes_[f.cls].cpp.c_str(), f.stores.size(), f.printf ? 1 : 0);
    // ---- the slots that are a destructor: any class's function there is a deleting destructor (or a thunk to one)
    std::set<std::pair<std::size_t, std::size_t>> dtor_families;
    for (const Cls& k : classes_)
        for (const Decl& d : k.decls)
            for (const Fn& f : fns_) {
                if (f.va != static_cast<Va>(d.function)) continue;
                if (f.role == Role::Wrapper || f.role == Role::Dtor) dtor_families.insert(d.family);
                // (a thunk of a derived class's table for a base: it adjusts the object and goes to the wrapper)
                if (const auto* m = ir::get<ir::MethodDecl>(f.tree); m != nullptr)
                    for (const Node* n : ir::walk(f.tree))
                        if (const auto* c = ir::get<ir::Call>(n))
                            if (const auto v = callee(c->target))
                                if (const auto it = fn_at_.find(*v); it != fn_at_.end() && (fns_[it->second].role == Role::Wrapper || fns_[it->second].role == Role::Dtor) && ir::walk(f.tree).size() < 14)
                                    dtor_families.insert(d.family);
            }
    dtor_family_ = dtor_families;
    // ---- a function that two bases' tables hold is the override in one of them: the other's slot, when no class has a function of its own for it,
    // takes that function's signature, and has no source
    std::set<std::pair<std::size_t, std::size_t>> borrowed;
    for (const Cls& k : classes_)
        for (const std::vector<Decl>* decls : {&k.decls, &k.sec_decls})
            for (const Decl& d : *decls) {
                const auto f = fn_at_.find(static_cast<Va>(d.function));
                if (f == fn_at_.end() || fns_[f->second].role != Role::Virtual || sigs.contains(d.family)) continue;
                if (const auto own = sigs.find(decl_of(fns_[f->second]).family); own != sigs.end()) {
                    Sig same = own->second;   // (a copy: the map is added to)
                    sigs.emplace(d.family, std::move(same));
                    borrowed.insert(d.family);
                }
            }
    for (const auto& [fam, sg] : sigs) {
        family_params_[fam] = sg.params.size();
        if (std::holds_alternative<ir::VoidType>(sg.ret->body)) family_void_.insert(fam);
    }
    // ---- rewrite every function
    for (Fn& f : fns_) {
        switch (f.role) {
            case Role::Free: case Role::Thunk: function_node(f); break;
            case Role::Wrapper: break;
            default: method_node(f); break;
        }
    }

    // ---- a constructor that only hands its arguments to its base's (they stay in their registers: the decompiler shows no parameter and no argument)
    for (int round = 0; round < 3; ++round)
        for (Fn& f : fns_) {
            if (f.role != Role::Ctor) continue;
            auto* m = ir::get<ir::MethodDecl>(f.tree);
            auto& body = body_list(*m);
            if (!m->params.empty() || body.empty()) continue;
            auto* cc = ir::get<ir::CtorCall>(body[0]);
            if (cc == nullptr || !cc->args.empty() || !cc->sym || !cc->sym->owner) continue;
            for (const Fn& b : fns_) {
                if (b.role != Role::Ctor || classes_[b.cls].cpp != *cc->sym->owner || b.va == f.va) continue;
                const auto* bm = ir::get<ir::MethodDecl>(b.tree);
                for (const Node* bp : bm->params) {
                    const auto* param = ir::get<ir::Param>(bp);
                    ir::Param np;
                    np.sym = ir::make_sym(ir::SymKind::Param, std::format("param_{}", m->params.size() + 2), std::nullopt, false, param->type);
                    np.type = param->type;
                    cc->args.push_back(mk_.name(np.sym, np.type));
                    m->params.push_back(mk_.make(std::move(np)));
                }
                break;
            }
        }
    // ---- members of each class
    for (std::size_t i = 0; i < classes_.size(); ++i) {
        Cls& k = classes_[i];
        auto add_method = [&](Fn* f, const std::string& kind, std::vector<std::string> mods) {
            auto* m = ir::get<ir::MethodDecl>(f->tree);
            m->kind = kind;
            m->name = f->member;
            m->mods = std::move(mods);
            m->sym = ir::make_sym(kind == "ctor" ? ir::SymKind::Ctor : ir::SymKind::Method, f->member, k.cpp, false);
            k.members.push_back(f->tree);
        };
        std::vector<Decl> all_decls = k.decls;
        all_decls.insert(all_decls.end(), k.sec_decls.begin(), k.sec_decls.end());
        std::map<std::pair<std::size_t, std::size_t>, std::uint64_t> declared;   // (a family two of the class's tables hold -- two bases that share it -- is one override)
        for (const Decl& d : all_decls) {
            if (!k.decls.empty() && &d >= &all_decls[k.decls.size()] && dtor_families.contains(d.family)) continue;   // (the destructor is declared once)
            Fn* impl = nullptr;
            for (Fn& f : fns_)
                if ((f.role == Role::Virtual || f.role == Role::Dtor || f.role == Role::Wrapper) && f.cls == i && f.va == static_cast<Va>(d.function)) impl = &f;
            if (!dtor_families.contains(d.family)) {
                if (const auto [at, first] = declared.emplace(d.family, d.function); !first) {
                    if (at->second != d.function && impl != nullptr && impl->role == Role::Virtual) {
                        // (the other base's override, a function of its own: kept, by a name of its own, not virtual -- C++ overrides both bases' at once)
                        impl->member = std::format("{}_{:06x}", impl->member, impl->va - base_);
                        add_method(impl, "method", {});
                    }
                    continue;
                }
            }
            const bool dtor_slot = dtor_families.contains(d.family);
            if (dtor_slot) {
                Fn* dt = nullptr;
                for (Fn& f : fns_)
                    if (f.role == Role::Dtor && f.cls == i) dt = &f;
                if (dt != nullptr) {
                    add_method(dt, "dtor", {d.overrides ? "override" : "virtual"});
                } else {
                    ir::MethodDecl m;
                    m.kind = "dtor";
                    m.name = "~" + k.leaf;
                    m.mods = {d.overrides ? "override" : "virtual"};
                    m.body = std::vector<Node*>{};
                    m.sym = ir::make_sym(ir::SymKind::Method, *m.name, k.cpp, false);
                    k.members.push_back(mk_.make(std::move(m)));
                }
                ++stats_.virtuals;
                continue;
            }
            if (impl != nullptr && impl->role == Role::Virtual && borrowed.contains(d.family)) impl = nullptr;   // (written in the slot it is the override of)
            const Sig& sg = sigs[d.family];
            std::vector<std::string> mods = {d.overrides ? "override" : "virtual"};
            if (impl != nullptr && impl->role == Role::Virtual) {
                auto* m = ir::get<ir::MethodDecl>(impl->tree);
                std::vector<Node*> prologue;
                for (std::size_t a = 0; a < m->params.size() && a < sg.params.size(); ++a) {
                    auto* p = ir::get<ir::Param>(m->params[a]);
                    if (!(*p->type == *sg.params[a])) {
                        const auto word = [](const TypeP& t) { return ptr_of(t) != nullptr || scalar_bytes(t) == 4; };
                        if (pointer_ == 4 && word(p->type) && !is_float(p->type) && word(sg.params[a]) && takes_as(*impl, a, sg.params[a])) continue;
                        ir::Local l;
                        l.sym = ir::make_sym(ir::SymKind::Local, p->sym->name, std::nullopt, false, p->type);
                        l.type = p->type;
                        ir::SymP renamed = ir::make_sym(ir::SymKind::Param, std::format("arg{}", a + 2), std::nullopt, false, sg.params[a]);
                        l.init = mk_.cast(mk_.name(renamed, sg.params[a]), p->type);
                        prologue.push_back(mk_.make(std::move(l)));
                        p->sym = renamed;
                        p->type = sg.params[a];
                    }
                }
                while (m->params.size() < sg.params.size()) {
                    ir::Param p;
                    p.sym = ir::make_sym(ir::SymKind::Param, std::format("arg{}", m->params.size() + 2), std::nullopt, false, sg.params[m->params.size()]);
                    p.type = sg.params[m->params.size()];
                    m->params.push_back(mk_.make(std::move(p)));
                }
                auto& body = body_list(*m);
                body.insert(body.begin(), prologue.begin(), prologue.end());
                const bool impl_void = !m->ret || std::holds_alternative<ir::VoidType>(m->ret->body);
                const bool fam_void = std::holds_alternative<ir::VoidType>(sg.ret->body);
                for (Node* n : ir::walk(impl->tree))
                    if (auto* r = ir::get<ir::Return>(n); r != nullptr && r->expr != nullptr && !impl_void && !fam_void && !(*m->ret == *sg.ret))
                        r->expr = mk_.cast(r->expr, sg.ret);
                if (fam_void && !impl_void)
                    for (Node* n : ir::walk(impl->tree))
                        if (auto* r = ir::get<ir::Return>(n); r != nullptr) r->expr = nullptr;
                if (!fam_void && impl_void) {
                    // (a body that ends in a call -- a jump through a table the decompiler took as one -- hands back what it returns)
                    const auto bare_label = [](const Node* x) {
                        const auto* l = ir::get<ir::Labeled>(x);
                        if (l == nullptr) return false;
                        if (const auto* v = std::get_if<std::vector<Node*>>(&l->body)) return v->empty();
                        return std::get<Node*>(l->body) == nullptr;
                    };
                    std::size_t end = body.size();
                    const auto bare_return = [](const Node* x) { const auto* r = ir::get<ir::Return>(x); return r != nullptr && r->expr == nullptr; };
                    while (end > 0 && (ir::is<ir::Goto>(body[end - 1]) || bare_label(body[end - 1]) || bare_return(body[end - 1]))) --end;
                    if (end > 0)
                        if (const auto* es = ir::get<ir::ExprStmt>(body[end - 1]); es != nullptr && ir::is<ir::Call>(strip(es->expr))) {
                            Node* c = strip(es->expr);
                            c->type = sg.ret;
                            if (auto* call = ir::get<ir::Call>(c); call != nullptr) {   // (a call through the table names what it returns)
                                if (call->typeargs.empty()) call->typeargs.push_back(sg.ret);
                                else if (std::holds_alternative<TypeP>(call->typeargs[0])) call->typeargs[0] = sg.ret;
                            }
                            body[end - 1] = mk_.make(ir::Return{c});
                        }
                }
                m->ret = sg.ret;
                add_method(impl, "method", mods);
            } else {
                ir::MethodDecl m;
                m.kind = "method";
                m.name = member_name(d.family);
                for (std::size_t a = 0; a < sg.params.size(); ++a) {
                    ir::Param p;
                    p.sym = ir::make_sym(ir::SymKind::Param, std::format("arg{}", a + 2), std::nullopt, false, sg.params[a]);
                    p.type = sg.params[a];
                    m.params.push_back(mk_.make(std::move(p)));
                }
                m.ret = sg.any ? sg.ret : ir::void_type();
                if (d.pure) {
                    mods.push_back("pure");
                } else {
                    mods.push_back("stub");   // no source recovered for it: the body stops the program
                    m.body = std::vector<Node*>{};
                }
                m.mods = mods;
                m.sym = ir::make_sym(ir::SymKind::Method, *m.name, k.cpp, false);
                k.members.push_back(mk_.make(std::move(m)));
            }
            ++stats_.virtuals;
        }
        const bool has_dtor = std::any_of(k.members.begin(), k.members.end(), [](Node* n) {
            const auto* m = ir::get<ir::MethodDecl>(n);
            return m != nullptr && m->kind == "dtor";
        });
        for (Fn& f : fns_) {
            if (f.cls != i) continue;
            auto* m = ir::get<ir::MethodDecl>(f.tree);
            if (f.role == Role::Dtor && !has_dtor) {   // (a destructor no table holds: the class's, not virtual)
                m->ret = TypeP();
                add_method(&f, "dtor", {});
            } else if (f.role == Role::Ctor) {
                m->ret = TypeP();
                add_method(&f, "ctor", {});
                ++stats_.constructors;
            } else if (f.role == Role::Method) {
                add_method(&f, "method", {});
            } else if (f.role == Role::Init) {
                m->ret = class_ptr(i);
                add_method(&f, "method", {});
                ++stats_.init_methods;
            }
        }
    }
    (void)out;
    return layout_and_unit();
}

// ---------------------------------------------------------------------------------------------------------------- the unit

namespace {

// The lists a statement holds, each given to `see` and put back.
void lists_of(Node* st, const std::function<void(std::vector<Node*>&)>& see) {
    const auto suite = [&](ir::Suite& body) {
        std::vector<Node*> inner = ir::statements(body);
        see(inner);
        body = std::move(inner);
    };
    if (auto* b = ir::get<ir::Block>(st)) see(b->stmts);
    else if (auto* i = ir::get<ir::If>(st)) suite(i->then), suite(i->orelse);
    else if (auto* w = ir::get<ir::While>(st)) suite(w->body);
    else if (auto* d = ir::get<ir::DoWhile>(st)) suite(d->body);
    else if (auto* fr = ir::get<ir::For>(st)) suite(fr->body);
    else if (auto* lb = ir::get<ir::Labeled>(st)) suite(lb->body);
    else if (auto* sw = ir::get<ir::Switch>(st)) {
        for (Node* c : sw->cases)
            if (auto* cs = ir::get<ir::Case>(c)) see(cs->body);
    } else if (auto* t = ir::get<ir::Try>(st)) {
        if (auto* held = ir::get<ir::Block>(t->body)) see(held->stmts);
        for (Node* c : t->catches)
            if (auto* ca = ir::get<ir::Catch>(c))
                if (auto* held = ir::get<ir::Block>(ca->body)) see(held->stmts);
    }
}

}  // namespace

// A function that returns an object of a class with a constructor is given the place for it before its own arguments, and gives that place back. It is written as
// what it was, the object returned by value (WB32's 405380 and CB32's 403160 are `return member;`): Visual C++ makes the place the first argument again, and with
// it what clears the object away if an exception comes before the return, which no other way of writing it makes.
// A caller that uses the object in one statement and destroys it right behind had no variable for it: `show(s->name())`. Where it is used longer the call is given
// its place as before, through a pointer to the kind of function the compiler makes of it.
void Recoverer::objects_by_value() {
    if (pointer_ != 4) return;
    std::map<std::string, std::size_t> by_cpp;
    for (std::size_t i = 0; i < classes_.size(); ++i) by_cpp[classes_[i].cpp] = i;
    const auto bare = [](Node* x) {
        x = strip(x);
        while (const auto* cs = ir::get<ir::Cast>(x)) x = strip(cs->x);
        return x;
    };
    const auto mentions = [](Node* tree, const std::string& name) {
        std::size_t n = 0;
        for (const Node* x : ir::walk(tree)) {
            if (const auto* nm = ir::get<ir::Name>(x); nm != nullptr && nm->sym && nm->sym->name == name) ++n;
            if (const auto* at = ir::get<ir::AddressOf>(x); at != nullptr && at->sym && at->sym->name == name) ++n;
        }
        return n;
    };
    const auto called_or_named = [&](const ir::Call& c) -> std::optional<Va> {
        if (const auto to = called_by(c)) return to;
        const auto it = c.sym ? method_at_.find({c.sym->owner.value_or(""), c.sym->name}) : method_at_.end();
        return it == method_at_.end() ? std::nullopt : std::optional(it->second);
    };
    // ---- which functions may be: each only called, by its name, with as many arguments as it takes
    std::set<Va> other;
    for (const Fn& f : fns_) {
        std::set<const Node*> called;
        for (Node* n : ir::walk(f.tree)) {
            const auto* c = ir::get<ir::Call>(n);
            if (c == nullptr) continue;
            if (!c->sym && c->target != nullptr) called.insert(bare(c->target));
            const auto to = called_or_named(*c);
            const auto it = to ? fn_at_.find(*to) : fn_at_.end();
            if (it == fn_at_.end()) continue;
            const auto* m = ir::get<ir::MethodDecl>(fns_[it->second].tree);
            if (!called_by(*c) || m == nullptr || m->params.size() != c->args.size()) other.insert(*to);
        }
        for (Node* n : ir::walk(f.tree))
            if (ir::is<ir::Name>(n) && !called.contains(n))
                if (const auto va = callee(n)) other.insert(*va);
    }
    std::map<Va, std::size_t> gives;   // (a function, and the class of the object it returns)
    struct Made {
        std::size_t cls = 0;
        Node* place = nullptr;
    };
    // whether an expression makes an object in a place it is given: by its constructor, or by a function that returns one
    const auto makes = [&](Node* x) -> std::optional<Made> {
        if (const auto* nw = ir::get<ir::New>(x); nw != nullptr && nw->outer != nullptr && nw->sym && nw->sym->owner) {
            const auto k = by_cpp.find(*nw->sym->owner);
            return k != by_cpp.end() ? std::optional(Made{k->second, nw->outer}) : std::nullopt;
        }
        const auto* c = ir::get<ir::Call>(x);
        const auto to = c != nullptr && !c->args.empty() ? called_by(*c) : std::nullopt;
        const auto k = to ? gives.find(*to) : gives.end();
        return k != gives.end() ? std::optional(Made{k->second, c->args[0]}) : std::nullopt;
    };
    struct Way {
        ir::Return* leaves = nullptr;
        Node* value = nullptr;    // what makes the object
        Node* before = nullptr;   // ... and the statement that does, where the return only gives the place back
    };
    // the returns of a function, each of an object made in `place`; none when one is of anything else, or the place is used for more
    const auto ways_of = [&](Fn& f, const std::string& place, std::optional<std::size_t>& cls) -> std::vector<Way> {
        std::vector<Way> ways;
        bool fine = true;
        std::size_t uses = 0;
        std::function<void(std::vector<Node*>&)> see = [&](std::vector<Node*>& list) {
            for (std::size_t i = 0; i < list.size(); ++i) {
                lists_of(list[i], see);
                auto* r = ir::get<ir::Return>(list[i]);
                if (r == nullptr) continue;
                Way way{.leaves = r};
                Node* value = r->expr;
                if (value != nullptr && is_name(bare(value), place)) {
                    std::size_t at = i;   // (the statement before it: not where the destructor of a variable of the function was)
                    for (; at > 0; --at) {
                        const auto* none = ir::get<ir::ExprStmt>(list[at - 1]);
                        if (!ir::is<ir::Empty>(list[at - 1]) && (none == nullptr || (none->expr != nullptr && !ir::is<ir::Empty>(none->expr)))) break;
                    }
                    const auto* e = at > 0 ? ir::get<ir::ExprStmt>(list[at - 1]) : nullptr;
                    value = e != nullptr ? e->expr : nullptr;
                    way.before = value != nullptr ? list[at - 1] : nullptr;
                }
                way.value = value != nullptr ? bare(value) : nullptr;
                const auto made = way.value != nullptr ? makes(way.value) : std::nullopt;
                if (!made || !is_name(bare(made->place), place) || (cls && *cls != made->cls)) {
                    fine = false;
                    continue;
                }
                cls = made->cls;
                uses += way.before != nullptr ? 2 : 1;
                ways.push_back(way);
            }
        };
        see(body_list(*ir::get<ir::MethodDecl>(f.tree)));
        return fine && uses == mentions(f.tree, place) ? ways : std::vector<Way>();
    };
    const auto place_name = [&](const Fn& f) -> std::string {
        const auto* m = ir::get<ir::MethodDecl>(f.tree);
        if (m == nullptr || (f.role != Role::Free && f.role != Role::Method) || f.synthetic || f.printf || f.open_list || !f.thunk_to.empty() || !f.cleans_up || other.contains(f.va) ||
            m->params.empty() || library_function(f))
            return {};
        const auto* p = ir::get<ir::Param>(m->params[0]);
        return p != nullptr && p->sym && (scalar_bytes(p->type) == pointer_ || ptr_of(p->type) != nullptr) ? p->sym->name : std::string();
    };
    for (bool grew = true; grew;) {   // (a function may give back what another gives it)
        grew = false;
        for (Fn& f : fns_) {
            const std::string place = gives.contains(f.va) ? std::string() : place_name(f);
            std::optional<std::size_t> cls;
            if (place.empty() || ways_of(f, place, cls).empty()) continue;
            gives[f.va] = *cls;
            grew = true;
        }
    }
    if (gives.empty()) return;

    std::set<const Node*> done;
    // the object itself, no place given for it
    const auto by_value = [&](Node* x, std::size_t cls) {
        if (auto* nw = ir::get<ir::New>(x)) {
            nw->outer = nullptr;
            nw->sym = std::make_shared<ir::Sym>(*nw->sym);
            nw->sym->flags.push_back("value");
        } else {
            auto* c = ir::get<ir::Call>(x);
            c->args.erase(c->args.begin());
        }
        x->type = ir::class_type(classes_[cls].cpp);
        done.insert(x);
    };
    // the statements `gone` out of the function, and the declarations of `names`
    const auto take_out = [&](Fn& f, const std::set<const Node*>& gone, const std::set<std::string>& names) {
        std::function<void(std::vector<Node*>&)> drop = [&](std::vector<Node*>& list) {
            for (Node* st : list) lists_of(st, drop);
            std::erase_if(list, [&](const Node* st) {
                const auto* l = ir::get<ir::Local>(st);
                return gone.contains(st) || (l != nullptr && l->sym && names.contains(l->sym->name));
            });
        };
        if (!gone.empty() || !names.empty()) drop(body_list(*ir::get<ir::MethodDecl>(f.tree)));
    };
    // `made = 0; ... made = made | 1;`, which nothing else reads: whether the object is there yet, for what clears it away. The compiler keeps it.
    const auto drop_flags = [&](Fn& f) {
        std::map<std::string, std::size_t> uses;
        std::map<std::string, std::vector<const Node*>> sets;
        for (Node* n : ir::walk(f.tree)) {
            const auto* e = ir::get<ir::ExprStmt>(n);
            const auto* a = e != nullptr ? ir::get<ir::Assign>(e->expr) : nullptr;
            const auto* to = a != nullptr ? ir::get<ir::Name>(strip(a->target)) : nullptr;
            if (to == nullptr || !to->sym) continue;
            const auto* sum = !a->op ? ir::get<ir::Binary>(bare(a->value)) : nullptr;
            const bool added = sum != nullptr && sum->op == "|" && is_name(bare(sum->left), to->sym->name) && int_of(sum->right);
            if (!added && !int_of(a->value)) continue;
            uses[to->sym->name] += added ? 2 : 1;
            sets[to->sym->name].push_back(n);
        }
        std::set<std::string> names;
        std::set<const Node*> gone;
        for (const Node* n : ir::walk(f.tree)) {
            const auto* l = ir::get<ir::Local>(n);
            if (l == nullptr || !l->sym || l->init != nullptr || l->sym->name.find("Stack_") == std::string::npos) continue;
            const auto it = uses.find(l->sym->name);
            if (it == uses.end() || it->second != mentions(f.tree, l->sym->name)) continue;
            names.insert(l->sym->name);
            gone.insert(sets[l->sym->name].begin(), sets[l->sym->name].end());
        }
        take_out(f, gone, names);
    };
    for (Fn& f : fns_) {
        if (!gives.contains(f.va)) continue;
        std::optional<std::size_t> cls;
        const std::vector<Way> ways = ways_of(f, place_name(f), cls);
        std::set<const Node*> gone;
        for (const Way& w : ways) {
            if (w.before != nullptr) {
                gone.insert(w.before);
                if (w.before->origin) w.value->origin = w.before->origin;
            }
            by_value(w.value, *cls);
            w.leaves->expr = w.value;
        }
        take_out(f, gone, {});
        drop_flags(f);
        auto* m = ir::get<ir::MethodDecl>(f.tree);
        m->params.erase(m->params.begin());
        m->ret = ir::class_type(classes_[*cls].cpp);
    }

    // ---- the callers
    struct Temporary {
        Node* value = nullptr;
        std::string variable;     // the frame's variable it is in ...
        std::int64_t into = 0;    // ... and how far into it: the engine may show several objects as one array
        std::size_t cls = 0;
    };
    const auto lowest = [](Node* n) {
        Va lo = 0;
        for (const Node* x : ir::walk(n))
            if (x->origin)
                if (const auto* a = std::get_if<ir::OriginAddresses>(x->origin.get()); a != nullptr)
                    for (const std::uint64_t at : a->at)
                        if (lo == 0 || static_cast<Va>(at) < lo) lo = static_cast<Va>(at);
        return lo;
    };
    std::size_t temporaries = 0, placed = 0;
    for (Fn& f : fns_) {
        auto* m = ir::get<ir::MethodDecl>(f.tree);
        if (m == nullptr) continue;
        std::map<std::string, bool> locals;   // (the frame's variables: whether each is an array)
        for (const Node* n : ir::walk(f.tree))
            if (const auto* l = ir::get<ir::Local>(n); l != nullptr && l->sym && l->type && l->init == nullptr) locals[l->sym->name] = std::holds_alternative<ir::ArrayType>(l->type->body);
        const auto frame_place = [&](Node* x) -> std::pair<std::string, std::int64_t> {   // (the array, `array + n`, or `&variable`)
            x = bare(x);
            std::int64_t into = 0;
            if (const auto* sum = ir::get<ir::Binary>(x); sum != nullptr && sum->op == "+" && int_of(sum->right)) {
                const auto* of = ir::get<ir::Name>(bare(sum->left));
                const auto* bytes = of != nullptr && of->sym && of->sym->type ? std::get_if<ir::ArrayType>(&of->sym->type->body) : nullptr;
                if (bytes == nullptr || scalar_bytes(bytes->elem) != 1) return {};
                into = *int_of(sum->right);
                x = bare(sum->left);
            }
            const auto* u = ir::get<ir::Unary>(x);
            const bool address = u != nullptr && u->op == "&";
            const auto* nm = ir::get<ir::Name>(address ? bare(u->x) : x);
            const auto it = nm != nullptr && nm->sym && nm->sym->name.find("Stack") != std::string::npos ? locals.find(nm->sym->name) : locals.end();
            return it != locals.end() && (address || it->second) ? std::pair(it->first, into) : std::pair(std::string(), std::int64_t{0});
        };
        // the objects a statement makes, in the order it makes them: the last argument is worked out first
        const auto made_by = [&](Node* st) {
            std::vector<Temporary> out;
            const std::function<void(Node*)> read = [&](Node* n) {
                if (n == nullptr) return;
                if (const auto* c = ir::get<ir::Call>(n)) {
                    for (auto it = c->args.rbegin(); it != c->args.rend(); ++it) read(*it);
                    read(c->target);
                } else if (const auto* nw = ir::get<ir::New>(n)) {
                    for (auto it = nw->args.rbegin(); it != nw->args.rend(); ++it) read(*it);
                } else {
                    ir::visit(*n, [&](auto& x) { x.each_child([&](Node*& child) { read(child); }); });
                }
                const auto made = done.contains(n) ? std::nullopt : makes(n);
                if (!made) return;
                if (const auto [name, into] = frame_place(made->place); !name.empty()) out.push_back({n, name, into, made->cls});
            };
            read(st);
            // (each in a place of its own, and the statement does nothing else with those variables)
            const std::vector<Temporary> seen = out;
            std::erase_if(out, [&](const Temporary& t) {
                const auto beside = std::ranges::count(seen, t.variable, &Temporary::variable);
                const auto same = std::ranges::count_if(seen, [&](const Temporary& o) { return o.variable == t.variable && o.into == t.into; });
                return same != 1 || static_cast<std::size_t>(beside) != mentions(st, t.variable);
            });
            return out;
        };
        std::function<void(std::vector<Node*>&)> write = [&](std::vector<Node*>& list) {
            for (std::size_t i = 0; i < list.size(); ++i) {
                lists_of(list[i], write);
                const auto* l = ir::get<ir::Local>(list[i]);
                if (!ir::is<ir::ExprStmt>(list[i]) && (l == nullptr || l->init == nullptr)) continue;
                const std::vector<Temporary> made = made_by(list[i]);
                // (all of them destroyed right behind it, the last made first: what the end of the statement does)
                bool all = !made.empty();
                for (std::size_t k = 0; k < made.size() && all; ++k) {
                    const Temporary& t = made[made.size() - 1 - k];
                    const auto* e = i + 1 + k < list.size() ? ir::get<ir::ExprStmt>(list[i + 1 + k]) : nullptr;
                    const auto* c = e != nullptr && e->expr != nullptr ? ir::get<ir::Call>(bare(e->expr)) : nullptr;
                    all = c != nullptr && c->sym && c->sym->name.starts_with("~") && c->sym->owner == classes_[t.cls].cpp && c->target != nullptr && frame_place(c->target) == std::pair(t.variable, t.into);
                }
                if (!all) continue;
                // `*(int *)&name()` given to a function: an inline function of the class gave it that (`operator const char *`), and the value went through the
                // register a call's value is in. Code built without optimisation shows where that function ended.
                std::vector<std::pair<Node*, std::size_t>> reads;
                for (Node* n : ir::walk(list[i])) {
                    const auto* c = ir::get<ir::Call>(n);
                    if (c == nullptr) continue;
                    for (Node* arg : c->args) {
                        Node* x = bare(arg);
                        const auto* u = ir::get<ir::Unary>(x);
                        if (u == nullptr || u->op != "*" || u->postfix || (scalar_bytes(x->type) != pointer_ && ptr_of(x->type) == nullptr)) continue;
                        if (const auto t = std::ranges::find(made, bare(u->x), &Temporary::value); t != made.end()) reads.emplace_back(x, t->cls);
                    }
                }
                if (!f.inlined.empty() || !f.frame_puts.empty()) {
                    const Va from = lowest(list[i]);
                    Va to = 0;
                    for (std::size_t j = i + 1; j < list.size(); ++j)
                        if (const Va at = lowest(list[j]); at > from && (to == 0 || at < to)) to = at;
                    const auto within = [&](const analyze::conventions::InlinedEnd& e) { return !e.last && from != 0 && e.at >= from && (to == 0 || e.at < to); };
                    if (static_cast<std::size_t>(std::ranges::count_if(f.inlined, within)) == reads.size()) std::erase_if(f.inlined, within);
                    else reads.clear();
                }
                for (const Temporary& t : made) {
                    auto* nw = ir::get<ir::New>(t.value);
                    Node* object = nw != nullptr ? mk_.make(std::move(*nw)) : mk_.make(std::move(*ir::get<ir::Call>(t.value)));
                    by_value(object, t.cls);
                    const TypeP was = t.value->type && ptr_of(t.value->type) != nullptr ? t.value->type : ir::i32_type();
                    t.value->kind = mk_.cast(mk_.unary("&", object, class_ptr(t.cls)), was)->kind;
                    t.value->type = was;
                }
                for (const auto& [x, cls] : reads) {
                    ir::Call gets;
                    gets.sym = ir::make_sym(ir::SymKind::Method, "first_word", classes_[cls].cpp, false);
                    gets.target = bare(ir::get<ir::Unary>(x)->x);
                    Node* word = mk_.make(std::move(gets), ir::i32_type());
                    x->kind = ptr_of(x->type) != nullptr ? mk_.cast(word, x->type)->kind : word->kind;
                    classes_[cls].first_word = true;
                }
                list.erase(list.begin() + static_cast<std::ptrdiff_t>(i) + 1, list.begin() + static_cast<std::ptrdiff_t>(i + 1 + made.size()));
                temporaries += made.size();
            }
        };
        if (f.cleans_up) {   // (where nothing clears such an object away when an exception comes, the source had none)
            const std::size_t before = temporaries;
            write(body_list(*m));
            std::set<std::string> unused;
            for (const auto& [name, array] : locals)
                if (temporaries != before && array && mentions(f.tree, name) == 0) unused.insert(name);
            take_out(f, {}, unused);
        }
        for (Node* n : ir::walk(f.tree)) {   // (the others are given their place)
            auto* c = ir::get<ir::Call>(n);
            const auto to = c != nullptr && !done.contains(n) ? called_by(*c) : std::nullopt;
            if (!to || !gives.contains(*to)) continue;
            if (!c->sym) c->target = bare(c->target);
            ir::SymP& of = c->sym ? c->sym : ir::get<ir::Name>(c->target)->sym;
            of = std::make_shared<ir::Sym>(*of);
            of->flags.push_back("returns-object");
            ++placed;
            if (n->type && ptr_of(n->type) != nullptr) {
                Node* call = mk_.make(std::move(*c), ir::i32_type());
                done.insert(call);
                n->kind = mk_.cast(call, n->type)->kind;
            } else {
                n->type = ir::i32_type();
            }
        }
    }
    if (env::get("CB_CPP_L2_TRACE").has_value())
        std::fprintf(stderr, "cpp_l2: %zu functions return an object; %zu of those objects are used in one statement, %zu are given a place\n", gives.size(), temporaries, placed);
}

// An object a function keeps in its frame: a constructor called on the room for it, and its destructor on every way out. In the source that is one
// declaration, `CDialog_42e010 object(self);`, and the destructor is said nowhere. The destructor may be one the compiler made (its class's source has
// none: it only calls the base's, and does not even store the table): such a class declares none, and the function is nobody's.
void Recoverer::local_objects() {
    std::map<std::string, std::size_t> by_cpp;
    for (std::size_t i = 0; i < classes_.size(); ++i) by_cpp[classes_[i].cpp] = i;
    const auto bare = [](const Node* x) {
        x = strip(x);
        while (const auto* cs = ir::get<ir::Cast>(x)) x = strip(cs->x);
        return x;
    };
    const auto derives = [&](std::size_t cls, std::size_t base) {
        for (std::optional<std::size_t> up = classes_[cls].base; up; up = classes_[*up].base)
            if (*up == base) return true;
        return false;
    };
    // ---- the destructors the compiler made: one parameter, and nothing done but a base's destructor called on it
    std::map<Va, std::size_t> made;   // (the class whose destructor it calls)
    struct Destroys {
        const Node* object = nullptr;
        std::size_t cls = 0;     // the class whose destructor it is, or (`made`) the base of the class whose it is
        std::optional<Va> made;
    };
    const auto destroys = [&](const Node* expr) -> std::optional<Destroys> {
        const auto* c = expr != nullptr ? ir::get<ir::Call>(bare(expr)) : nullptr;
        if (c == nullptr) return std::nullopt;
        if (c->sym && c->sym->name.starts_with("~") && c->sym->owner && c->target != nullptr) {
            const auto k = by_cpp.find(*c->sym->owner);
            if (k == by_cpp.end()) return std::nullopt;
            return Destroys{c->target, k->second, std::nullopt};
        }
        if (c->sym || c->args.size() != 1 || c->target == nullptr) return std::nullopt;
        const auto va = callee(c->target);
        const auto k = va ? made.find(*va) : made.end();
        if (k == made.end()) return std::nullopt;
        return Destroys{c->args[0], k->second, *va};
    };
    const auto statement_destroys = [&](const Node* st) -> std::optional<Destroys> {
        const auto* e = ir::get<ir::ExprStmt>(st);
        return e != nullptr ? destroys(e->expr) : std::nullopt;
    };
    const auto nothing = [](const Node* st) {
        const auto* e = ir::get<ir::ExprStmt>(st);
        return ir::is<ir::Comment>(st) || (e != nullptr && ir::is<ir::Empty>(e->expr));
    };
    for (bool grew = pointer_ == 4; grew;) {
        grew = false;
        for (const Fn& f : fns_) {
            const auto* m = ir::get<ir::MethodDecl>(f.tree);
            if (f.role != Role::Free || !f.thunk_to.empty() || !f.stores.empty() || made.contains(f.va) || m == nullptr || m->params.size() != 1) continue;
            const auto* self = ir::get<ir::Param>(m->params[0]);
            std::optional<Destroys> only;
            bool more = self == nullptr || !self->sym;
            for (const Node* st : ir::statements(m->body)) {
                if (nothing(st) || (ir::is<ir::Local>(st) && ir::get<ir::Local>(st)->init == nullptr)) continue;
                if (const auto* r = ir::get<ir::Return>(st); r != nullptr && (r->expr == nullptr || int_of(r->expr) || ir::is<ir::Name>(bare(r->expr)))) continue;
                const auto d = statement_destroys(st);
                if (!d || only) more = true;
                else only = d;
            }
            if (more || !only || !is_name(bare(only->object), self->sym->name)) continue;
            made[f.va] = only->cls;
            grew = true;
        }
    }
    if (pointer_ != 4) return;
    std::set<std::size_t> without;   // (classes whose source has no destructor)
    const auto has_own = [&](std::size_t cls) { return std::ranges::any_of(fns_, [&](const Fn& f) { return f.role == Role::Dtor && f.cls == cls; }); };
    for (const Fn& f : fns_)
        if (f.role == Role::Wrapper && f.real_dtor && made.contains(*f.real_dtor) && !has_own(f.cls)) without.insert(f.cls);

    // ---- a way out whose destructor the engine left as a call of the action of the exception record (it takes an action into a function once):
    // `lea ecx, [ebp-38h] / jmp the destructor` (without optimisation `call the destructor / ret`), with the frame's variables named by their place under the return address, four bytes on
    for (Fn& f : fns_) {
        if (f.role == Role::Wrapper || in_.image == nullptr) continue;
        std::map<std::string, std::pair<ir::SymP, TypeP>> places;   // (with the type it is declared with: two arrays made one are longer than the name's own type says)
        for (const Node* n : ir::walk(f.tree))
            if (const auto* l = ir::get<ir::Local>(n); l != nullptr && l->sym)
                if (const std::size_t at = l->sym->name.rfind("Stack_"); at != std::string::npos) places[l->sym->name.substr(at + 6)] = {l->sym, l->type ? l->type : l->sym->type};
        for (Node* n : ir::walk(f.tree)) {
            auto* c = ir::get<ir::Call>(n);
            if (c == nullptr || c->sym || !c->args.empty() || c->target == nullptr) continue;
            auto va = callee(c->target);
            if (const auto* nm = ir::get<ir::Name>(strip(c->target)); !va && nm != nullptr && nm->sym && nm->sym->name.starts_with("sub_"))   // (it is no function of the program: its name says where it is)
                if (const auto rva = text::parse_int<std::uint64_t>(std::string_view(nm->sym->name).substr(4), 16)) va = static_cast<Va>(base_ + *rva);
            if (!va || static_cast<std::uint64_t>(*va) < base_) continue;
            const auto bytes = in_.image->read_rva(static_cast<std::uint64_t>(*va) - base_, 12);
            if (!bytes || bytes->size() < 12) continue;
            const ByteView b = *bytes;
            if (b[0] != 0x8d || (b[1] != 0x4d && b[1] != 0x8d)) continue;
            const auto word = [&](std::size_t at) { return static_cast<std::int32_t>(b[at] | b[at + 1] << 8 | b[at + 2] << 16 | static_cast<std::uint32_t>(b[at + 3]) << 24); };
            const std::int32_t disp = b[1] == 0x4d ? static_cast<std::int8_t>(b[2]) : word(2);
            const std::size_t jump = b[1] == 0x4d ? 3 : 6;
            if ((b[jump] != 0xe9 && (b[jump] != 0xe8 || b[jump + 5] != 0xc3)) || disp >= 0) continue;
            const auto to = fn_at_.find(static_cast<Va>(static_cast<std::int64_t>(*va) + static_cast<std::int64_t>(jump) + 5 + word(jump + 1)));
            auto place = places.find(std::format("{:x}", -disp + 4));
            std::int64_t into = 0;   // (the engine may show two objects beside each other as one array of bytes: the second is inside it)
            if (place == places.end())
                for (auto near = places.begin(); near != places.end(); ++near) {
                    const auto* bytes_of = near->second.second ? std::get_if<ir::ArrayType>(&near->second.second->body) : nullptr;
                    const auto at = text::parse_int<std::int64_t>(near->first, 16);
                    if (!at || bytes_of == nullptr || !bytes_of->count) continue;
                    const std::int64_t inside = *at - (-disp + 4);
                    if (inside > 0 && inside < static_cast<std::int64_t>(*bytes_of->count) * scalar_bytes(bytes_of->elem)) place = near, into = inside;
                }
            if (to == fn_at_.end() || place == places.end()) continue;
            const Fn& d = fns_[to->second];
            if (d.role != Role::Dtor && !made.contains(d.va)) continue;
            const TypeP t = place->second.second;
            Node* object = mk_.name(place->second.first, t);
            if (!t || !std::holds_alternative<ir::ArrayType>(t->body)) object = mk_.unary("&", object, t ? ir::pointer_to(t) : ir::pointer_to(ir::void_type()));
            if (into != 0) object = mk_.binary("+", mk_.cast(object, ir::i32_type()), mk_.lit(into, ir::i32_type()), ir::i32_type());
            if (d.role == Role::Dtor) {
                c->target = mk_.cast(object, class_ptr(d.cls));
                c->sym = ir::make_sym(ir::SymKind::Method, d.member, classes_[d.cls].cpp, false);
                c->form = ir::CallForm::Direct;
            } else {
                c->target = mk_.name(ir::make_sym(ir::SymKind::Function, d.name, std::nullopt, true), ir::i32_type());
                c->args.push_back(mk_.cast(object, ir::i32_type()));
            }
        }
    }

    // ---- the objects
    const auto mentions = [](const Node* tree, const std::string& name) {
        std::size_t n = 0;
        for (const Node* x : ir::walk(const_cast<Node*>(tree))) {
            if (const auto* nm = ir::get<ir::Name>(x); nm != nullptr && nm->sym && nm->sym->name == name) ++n;
            if (const auto* at = ir::get<ir::AddressOf>(x); at != nullptr && at->sym && at->sym->name == name) ++n;
        }
        return n;
    };
    const auto simple = [](const Node* expr) {   // (a value the destructor between it and the return cannot change)
        if (expr != nullptr)
            for (const Node* x : ir::walk(const_cast<Node*>(expr)))
                if (const auto* nm = ir::get<ir::Name>(x); nm != nullptr && nm->sym && nm->sym->kind != ir::SymKind::Local && nm->sym->kind != ir::SymKind::Param) return false;
                else if (ir::is<ir::Call>(x) || ir::is<ir::New>(x) || ir::is<ir::Index>(x) || ir::is<ir::Select>(x) || ir::is<ir::Assign>(x) || (ir::is<ir::Unary>(x) && ir::get<ir::Unary>(x)->op == "*")) return false;
        return true;
    };
    std::size_t objects = 0;
    const auto place_of = [&](const Node* x) -> const ir::Name* {   // (the array, or `&variable`)
        x = bare(x);
        if (const auto* u = ir::get<ir::Unary>(x); u != nullptr && u->op == "&") x = bare(u->x);
        return ir::get<ir::Name>(x);
    };
    for (Fn& f : fns_) {
        auto* m = ir::get<ir::MethodDecl>(f.tree);
        if (m == nullptr || f.role == Role::Thunk || f.role == Role::Wrapper || !f.thunk_to.empty()) continue;
        bool jumps = false;
        std::map<std::string, std::int64_t> rooms;   // (the frame's byte arrays, and the variables of one word)
        std::set<std::string> words;
        for (const Node* n : ir::walk(f.tree)) {
            if (ir::is<ir::Goto>(n) || ir::is<ir::Labeled>(n)) jumps = true;
            if (const auto* l = ir::get<ir::Local>(n); l != nullptr && l->sym && l->type && l->init == nullptr)
                if (const auto* a = std::get_if<ir::ArrayType>(&l->type->body); a != nullptr && a->count && a->elem && scalar_bytes(a->elem) == 1) rooms[l->sym->name] = static_cast<std::int64_t>(*a->count) / 4 * 4;   // (up to three bytes before the next variable are nobody's)
                else if (pointer_ == 4 && a == nullptr && scalar_bytes(l->type) == pointer_ && l->sym->name.find("Stack_") != std::string::npos) rooms[l->sym->name] = pointer_, words.insert(l->sym->name);
        }
        if (rooms.empty()) continue;
        std::vector<Node*>& top = body_list(*m);
        std::set<std::string> done;
        std::function<void(std::vector<Node*>&)> scan = [&](std::vector<Node*>& list) {
            for (std::size_t i = 0; i < list.size(); ++i) {
                lists_of(list[i], scan);
                auto* e = ir::get<ir::ExprStmt>(list[i]);
                if (e == nullptr || e->expr == nullptr) continue;
                // the constructor (or: the class's default one and a method that does what its real one did)
                Node* made_by = const_cast<Node*>(bare(e->expr));
                ir::Call* method = ir::get<ir::Call>(made_by);
                if (method != nullptr) made_by = method->target != nullptr ? const_cast<Node*>(bare(method->target)) : nullptr;
                const auto* nw = made_by != nullptr ? ir::get<ir::New>(made_by) : nullptr;
                if (nw == nullptr || nw->outer == nullptr || !nw->sym || !nw->sym->owner) continue;
                const auto* place = place_of(nw->outer);
                const auto cls = by_cpp.find(*nw->sym->owner);
                if (place == nullptr || !place->sym || cls == by_cpp.end() || !rooms.contains(place->sym->name)) continue;
                if (words.contains(place->sym->name) == ir::is<ir::Name>(bare(nw->outer))) continue;   // (what a pointer leads to)
                const std::string name = place->sym->name;
                const std::size_t k = cls->second;
                // (the room holds all of the object the program's code shows)
                std::int64_t extent = pointer_;
                for (std::optional<std::size_t> up = k; up; up = classes_[*up].base)
                    for (const auto& [off, field] : classes_[*up].fields) extent = std::max(extent, off + field.bytes);
                if (extent > rooms[name]) continue;
                std::size_t inside = 0;
                for (std::size_t q = i; q < list.size(); ++q) inside += mentions(list[q], name);
                if (inside != mentions(f.tree, name) || mentions(list[i], name) != 1) continue;
                const auto ends = [&](const Node* st) -> std::optional<Destroys> {
                    const auto d = statement_destroys(st);
                    const auto* of = d ? place_of(d->object) : nullptr;
                    if (of == nullptr || !of->sym || of->sym->name != name) return std::nullopt;
                    if (d->made ? !derives(k, d->cls) || has_own(k) : d->cls != k) return std::nullopt;
                    return d;
                };
                std::size_t end = i + 1;
                while (end < list.size() && !ends(list[end])) ++end;
                std::size_t after = 0;
                for (std::size_t q = end + 1; q < list.size(); ++q) after += mentions(list[q], name);
                if (after != 0) continue;
                // (or the ways part and each ends with the destructor, before they meet at the return)
                std::vector<Node*> gone;
                std::set<Va> compilers;
                std::size_t joined = list.size();
                const std::function<bool(const Node*, std::vector<Node*>&, std::set<Va>&)> closes = [&](const Node* st, std::vector<Node*>& ended, std::set<Va>& of) {
                    std::vector<std::vector<Node*>> ways;
                    if (const auto* b = ir::get<ir::Block>(st)) ways.push_back(b->stmts);
                    else if (const auto* iff = ir::get<ir::If>(st)) ways = {ir::statements(iff->then), ir::statements(iff->orelse)};
                    if (ways.empty()) return false;
                    for (const std::vector<Node*>& way : ways) {
                        std::size_t at = way.size();
                        bool closed = false;
                        while (at > 0 && !closed) {
                            Node* last = way[--at];
                            if (nothing(last)) continue;
                            if (const auto d = ends(last)) {
                                closed = true;
                                ended.push_back(last);
                                if (d->made) of.insert(*d->made);
                                continue;
                            }
                            const auto* e2 = ir::get<ir::ExprStmt>(last);   // (the value to return, put by)
                            const auto* a2 = e2 != nullptr ? ir::get<ir::Assign>(e2->expr) : nullptr;
                            if (a2 != nullptr && !a2->op && ir::is<ir::Name>(strip(a2->target)) && simple(a2->target) && simple(a2->value) && mentions(last, name) == 0) continue;
                            if (!closes(last, ended, of)) return false;
                            closed = true;
                        }
                        if (!closed) return false;
                    }
                    return true;
                };
                if (end == list.size())
                    for (std::size_t q = list.size(); q-- > i + 1;) {
                        if (nothing(list[q])) continue;
                        if (const auto* r = ir::get<ir::Return>(list[q])) {
                            if (!simple(r->expr) || mentions(list[q], name) != 0) break;
                            continue;
                        }
                        if (closes(list[q], gone, compilers)) joined = q;
                        else gone.clear(), compilers.clear();
                        break;
                    }
                // every return on the way has the destructor before it, and nothing else leaves
                bool right = end < list.size() || joined < list.size() || ir::is<ir::Return>(list.back());
                std::size_t destroyed = 0;
                const std::function<void(std::vector<Node*>&, std::size_t, std::size_t, bool, bool)> check = [&](std::vector<Node*>& in, std::size_t from, std::size_t to, bool loop, bool breakable) {
                    for (std::size_t q = from; q < to; ++q) {
                        Node* st = in[q];
                        if (ends(st)) ++destroyed;
                        if ((ir::is<ir::Break>(st) && !breakable) || (ir::is<ir::Continue>(st) && !loop)) right = false;
                        if (const auto* r = ir::get<ir::Return>(st)) {
                            std::size_t back = q;
                            std::optional<Destroys> d;
                            while (back > from && !d) {
                                --back;
                                d = ends(in[back]);
                                if (!d && !nothing(in[back]) && !statement_destroys(in[back])) break;
                            }
                            if (!d || !simple(r->expr) || mentions(st, name) != 0) right = false;
                            else {
                                gone.push_back(in[back]);
                                if (d->made) compilers.insert(*d->made);
                            }
                        }
                        const bool is_loop = ir::is<ir::While>(st) || ir::is<ir::DoWhile>(st) || ir::is<ir::For>(st);
                        lists_of(st, [&](std::vector<Node*>& inner) { check(inner, 0, inner.size(), loop || is_loop, breakable || is_loop || ir::is<ir::Switch>(st)); });
                    }
                };
                check(list, i + 1, joined < list.size() ? joined + 1 : end, false, false);
                if (!right || destroyed != gone.size()) continue;
                bool scoped = false;   // (what follows the destructor: a return of a simple value, or the end of the function; anything else, and the object has a block)
                if (end < list.size()) {
                    const auto d = ends(list[end]);
                    if (d->made) compilers.insert(*d->made);
                    std::size_t next = end + 1;
                    while (next < list.size() && nothing(list[next])) ++next;
                    const auto* r = next < list.size() ? ir::get<ir::Return>(list[next]) : nullptr;
                    scoped = !(r != nullptr ? simple(r->expr) : next == list.size() && &list == &top);
                    gone.push_back(list[end]);
                }
                if (jumps) {   // (the object is in a block of its own that no jump enters or leaves)
                    if (end >= list.size()) continue;
                    std::map<std::string, std::size_t> labels, gotos, all_labels, all_gotos;
                    const auto count = [&](Node* tree, std::map<std::string, std::size_t>& to, std::map<std::string, std::size_t>& from) {
                        for (const Node* n : ir::walk(tree)) {
                            if (const auto* g = ir::get<ir::Goto>(n)) ++from[g->label.value_or("")];
                            if (const auto* l = ir::get<ir::Labeled>(n)) ++to[l->label.value_or("")];
                        }
                    };
                    for (std::size_t q = i; q <= end; ++q) count(list[q], labels, gotos);
                    count(f.tree, all_labels, all_gotos);
                    if (std::ranges::any_of(gotos, [&](const auto& g) { return !labels.contains(g.first); }) ||
                        std::ranges::any_of(labels, [&](const auto& l) { return all_gotos[l.first] != gotos[l.first]; }))
                        continue;
                    scoped = true;
                }
                // the declaration
                const std::size_t mark = name.rfind('_');
                const ir::SymP object = ir::make_sym(ir::SymKind::Local, "object_" + (mark == std::string::npos ? name : name.substr(mark + 1)), std::nullopt, false, ir::class_type(classes_[k].cpp));
                const auto address = [&] { return mk_.unary("&", mk_.name(object, ir::class_type(classes_[k].cpp)), class_ptr(k)); };
                ir::New init = *nw;
                init.outer = nullptr;
                ir::Local declared;
                declared.sym = object;
                declared.type = ir::class_type(classes_[k].cpp);
                declared.init = mk_.make(std::move(init), class_ptr(k));
                declared.mods.push_back("object");
                Node* declaration = mk_.make(std::move(declared));
                if (method != nullptr) {
                    method->target = address();
                    list.insert(list.begin() + static_cast<std::ptrdiff_t>(i), declaration);
                    ++end;
                } else {
                    list[i] = declaration;
                }
                for (Node* st : gone) st->kind = ir::Kind(std::in_place_type<ir::ExprStmt>, ir::ExprStmt{mk_.empty()});
                if (words.contains(name))   // (the object where its address is meant, and the word it is where it is read)
                    for (std::size_t q = i; q < list.size(); ++q) {
                        for (Node* n : ir::walk(list[q]))
                            if (const auto* u = ir::get<ir::Unary>(n); u != nullptr && u->op == "&" && is_name(u->x, name)) n->kind = address()->kind, n->type = class_ptr(k);
                        for (Node* n : ir::walk(list[q]))
                            if (const auto* nm = ir::get<ir::Name>(n); nm != nullptr && nm->sym && nm->sym->name == name) {
                                const TypeP word = n->type ? n->type : nm->sym->type ? nm->sym->type : scalar_of(pointer_, false);
                                n->kind = mk_.unary("*", mk_.cast(address(), ir::pointer_to(word)), word)->kind;
                                n->type = word;
                            }
                    }
                for (std::size_t q = i; q < list.size(); ++q)
                    for (Node* n : ir::walk(list[q])) {
                        if (auto* cs = ir::get<ir::Cast>(n); cs != nullptr && is_name(bare(cs->x), name)) {   // (through whatever the engine converted it: its address, as what is wanted)
                            if (n->type && *n->type == *class_ptr(k)) n->kind = address()->kind;
                            else cs->x = address();
                        }
                    }
                for (std::size_t q = i; q < list.size(); ++q)
                    for (Node* n : ir::walk(list[q]))
                        if (is_name(n, name)) {
                            const TypeP bytes = ir::pointer_to(ir::class_type("uint1"));
                            n->kind = ir::get<ir::Cast>(mk_.cast(address(), bytes)) != nullptr ? mk_.cast(address(), bytes)->kind : n->kind;
                            n->type = bytes;
                        }
                if (scoped) {
                    std::vector<Node*> held(list.begin() + static_cast<std::ptrdiff_t>(i), list.begin() + static_cast<std::ptrdiff_t>(end) + 1);
                    list.erase(list.begin() + static_cast<std::ptrdiff_t>(i), list.begin() + static_cast<std::ptrdiff_t>(end) + 1);
                    list.insert(list.begin() + static_cast<std::ptrdiff_t>(i), mk_.make(ir::Block{held}));
                }
                done.insert(name);
                if (!compilers.empty()) without.insert(k);
                std::int64_t& room = classes_[k].room;
                room = room == 0 ? rooms[name] : std::min(room, rooms[name]);
                ++objects;
            }
        };
        scan(top);
        std::erase_if(top, [&](const Node* st) {
            const auto* l = ir::get<ir::Local>(st);
            return l != nullptr && l->sym && done.contains(l->sym->name);
        });
    }
    // ---- a class without a destructor declares none; the compiler's functions nothing calls any more are nobody's
    std::set<const Node*> written;
    for (const Fn& f : fns_) written.insert(f.tree);
    for (const std::size_t k : without)
        std::erase_if(classes_[k].members, [&](const Node* member) {
            const auto* m = ir::get<ir::MethodDecl>(member);
            return m != nullptr && m->kind && *m->kind == "dtor" && !written.contains(member);
        });
    // (a class's own destructor that ends with its base's, which has none in the source: C++ runs that one by itself, and written down it would run twice)
    for (Fn& f : fns_)
        if (f.role == Role::Dtor)
            for (Node* n : ir::walk(f.tree)) {
                auto* e = ir::get<ir::ExprStmt>(n);
                const auto d = e != nullptr ? destroys(e->expr) : std::nullopt;
                if (d && d->made && ir::is<ir::This>(bare(d->object)) && derives(f.cls, d->cls)) e->expr = mk_.empty();
            }
    for (bool fell = true; fell;) {
        fell = false;
        std::set<Va> used;
        for (const Fn& f : fns_)
            if (f.role != Role::Wrapper)
                for (const Node* n : ir::walk(f.tree))
                    if (const auto* nm = ir::get<ir::Name>(n); nm != nullptr && nm->sym && nm->sym->kind == ir::SymKind::Function)
                        if (const auto va = callee(n)) used.insert(*va);
        for (Fn& f : fns_)
            if (f.role == Role::Free && made.contains(f.va) && !used.contains(f.va)) f.role = Role::Wrapper, f.implicit = true, fell = true;
    }
    written_destructors(made, by_cpp);
    if (env::get("CB_CPP_L2_TRACE").has_value()) std::fprintf(stderr, "cpp_l2: %zu objects of functions, %zu destructors the compiler made\n", objects, made.size());
}

// The destructors the compiler made that are called still: each that of a class which holds an object of the other and nothing else known, and does nothing
// itself (`Class_0046D0::~Class_0046D0() {}`). A compiler makes the same code of it: the exception frame is for the object it holds.
void Recoverer::written_destructors(const std::map<Va, std::size_t>& made, const std::map<std::string, std::size_t>& by_cpp) {
    const auto bare = [](const Node* x) {
        x = strip(x);
        while (const auto* cs = ir::get<ir::Cast>(x)) x = strip(cs->x);
        return x;
    };
    std::map<Va, std::size_t> own;   // (a function -> the class whose destructor it is)
    std::set<Va> not_called;         // (one whose address is used otherwise stays a function)
    for (const Fn& f : fns_) {
        std::set<const Node*> targets;
        for (const Node* n : ir::walk(f.tree))
            if (const auto* c = ir::get<ir::Call>(n); c != nullptr && c->target != nullptr && c->args.size() == 1) targets.insert(strip(c->target));
        for (const Node* n : ir::walk(f.tree))
            if (ir::is<ir::Name>(n) && !targets.contains(n))
                if (const auto va = callee(n)) not_called.insert(*va);
    }
    const auto abstract = [&](std::size_t cls) {
        for (std::optional<std::size_t> up = cls; up; up = classes_[*up].base)
            for (const Node* member : classes_[*up].members)
                if (const auto* m = ir::get<ir::MethodDecl>(member); m != nullptr && std::ranges::find(m->mods, "pure") != m->mods.end()) return true;
        return false;
    };
    for (bool grew = true; grew;) {
        grew = false;
        for (Fn& f : fns_) {
            if (f.role != Role::Free || !made.contains(f.va) || own.contains(f.va) || not_called.contains(f.va)) continue;
            std::optional<std::size_t> holds;
            for (const Node* n : ir::walk(f.tree)) {
                const auto* c = ir::get<ir::Call>(n);
                if (c == nullptr) continue;
                if (c->sym && c->sym->owner) {
                    if (const auto k = by_cpp.find(*c->sym->owner); k != by_cpp.end()) holds = k->second;
                } else if (const auto va = callee(c->target)) {
                    if (const auto k = own.find(*va); k != own.end()) holds = k->second;
                }
            }
            if (!holds || abstract(*holds)) continue;
            Cls k;
            k.leaf = k.cpp = k.name = std::format("Class_{:06X}", static_cast<std::uint64_t>(f.va) - base_);
            if (std::ranges::any_of(classes_, [&](const Cls& other) { return other.cpp == k.cpp; })) continue;
            k.decorated = "." + k.name;
            k.plain = true;
            ir::FieldDecl held;
            held.sym = ir::make_sym(ir::SymKind::Field, "held", k.cpp, false);
            held.type = ir::class_type(classes_[*holds].cpp);
            k.members.push_back(mk_.make(std::move(held)));
            auto* m = ir::get<ir::MethodDecl>(f.tree);
            f.role = Role::Dtor;
            f.cls = classes_.size();
            f.member = "~" + k.leaf;
            m->kind = "dtor";
            m->name = f.member;
            m->mods.clear();
            m->params.clear();
            m->ret = TypeP();
            m->body = std::vector<Node*>{mk_.make(ir::Comment{std::format("at {:#x}", f.va)})};
            m->sym = ir::make_sym(ir::SymKind::Method, f.member, k.cpp, false);
            k.members.push_back(f.tree);
            own[f.va] = f.cls;
            classes_.push_back(std::move(k));
            grew = true;
        }
    }
    if (own.empty()) return;
    for (Fn& f : fns_)
        for (Node* n : ir::walk(f.tree)) {
            const auto ends = [&](const Node* x) {   // (a call of one of them, as yet or already written as a destructor)
                const auto* c = ir::get<ir::Call>(bare(x));
                if (c == nullptr || c->target == nullptr) return false;
                if (c->sym) return c->sym->name.starts_with("~Class_");
                const auto va = callee(c->target);
                return va && own.contains(*va);
            };
            if (auto* e = ir::get<ir::ExprStmt>(n); e != nullptr && e->expr != nullptr) {   // (what it leaves in EAX is no result)
                if (const auto* a = ir::get<ir::Assign>(strip(e->expr)); a != nullptr && !a->op && ends(a->value)) e->expr = const_cast<Node*>(bare(a->value));
            } else {
                ir::visit(*n, [&](auto& k) {
                    k.each_child([&](Node*& child) {
                        if (child != nullptr && ir::is<ir::Call>(child) && ends(child)) child = mk_.cast(child, ir::i32_type());
                    });
                });
            }
        }
    for (Fn& f : fns_)
        for (Node* n : ir::walk(f.tree)) {
            auto* c = ir::get<ir::Call>(n);
            if (c == nullptr || c->sym || c->target == nullptr || c->args.size() != 1) continue;
            const auto va = callee(c->target);
            const auto k = va ? own.find(*va) : own.end();
            if (k == own.end()) continue;
            c->target = mk_.cast(c->args[0], class_ptr(k->second));
            c->args.clear();
            c->sym = ir::make_sym(ir::SymKind::Method, "~" + classes_[k->second].leaf, classes_[k->second].cpp, false);
            c->form = ir::CallForm::Direct;
            n->type = ir::void_type();
        }
    if (env::get("CB_CPP_L2_TRACE").has_value()) std::fprintf(stderr, "cpp_l2: %zu destructors the compiler made are written as those of classes that hold an object\n", own.size());
}

Recovered Recoverer::layout_and_unit() {
    Recovered out;
    local_objects();
    if (of_the_time_ && pointer_ == 4) {
        object_parameters();
        fold_values();   // (with the destructors gone from before the returns)
        returned_variables();
        narrow_results();
        returned_choices();
        pairs_by_value();
        compare_with_zero();
        objects_by_value();
        drop_results();
        mark_inlined();
        place_variables();
        write_gotos();
    }
    // ---- the members laid out, bases first (a class is after its bases)
    auto align_of = [&](std::int64_t bytes) { return std::min<std::int64_t>(std::max<std::int64_t>(bytes, 1), 8); };
    std::set<const ir::Sym*> raw;
    for (std::size_t i = 0; i < classes_.size(); ++i) {
        Cls& k = classes_[i];
        std::int64_t cur = k.plain ? 0 : pointer_;
        std::int64_t align = k.plain ? 1 : pointer_;
        if (k.base) {
            cur = classes_[*k.base].size;
            align = std::max(align, classes_[*k.base].align);
        }
        for (const auto& [b, mdisp] : k.secondary) {
            cur = std::max(cur, mdisp + classes_[b].size);
            align = std::max(align, classes_[b].align);
        }
        std::vector<Node*> fields;
        for (auto& [off, f] : k.fields) {
            const std::int64_t a = align_of(f.bytes);
            std::int64_t at = (cur + a - 1) / a * a;
            if (off < cur || off < at) {   // below what is laid out (a base's or a neighbour's): the accesses stay raw
                raw.insert(f.sym.get());
                continue;
            }
            if (off > cur) {
                ir::FieldDecl pad;
                pad.sym = ir::make_sym(ir::SymKind::Field, std::format("pad_{:x}", cur), k.cpp, false);
                pad.sym->flags.push_back("pad");
                pad.type = ir::array_of(ir::class_type("uint1"));
                std::get<ir::ArrayType>(const_cast<ir::Type&>(*pad.type).body).count = static_cast<std::uint64_t>(off - cur);
                fields.push_back(mk_.make(std::move(pad)));
            }
            ir::FieldDecl fd;
            fd.sym = f.sym;
            fd.type = f.type;
            fields.push_back(mk_.make(std::move(fd)));
            ++stats_.fields;
            cur = off + f.bytes;
            align = std::max(align, a);
        }
        // (the room an object has in a frame is its size, where the classes derived from it begin no member of their own before that)
        std::int64_t whole = k.room;
        for (const Cls& d : classes_)
            if (d.base && *d.base == i && !d.fields.empty()) whole = std::min(whole, d.fields.begin()->first);
        if (whole > (cur + align - 1) / align * align) {
            ir::FieldDecl pad;
            pad.sym = ir::make_sym(ir::SymKind::Field, std::format("pad_{:x}", cur), k.cpp, false);
            pad.sym->flags.push_back("pad");
            pad.type = ir::array_of(ir::class_type("uint1"));
            std::get<ir::ArrayType>(const_cast<ir::Type&>(*pad.type).body).count = static_cast<std::uint64_t>(whole - cur);
            fields.push_back(mk_.make(std::move(pad)));
            cur = whole;
        }
        k.align = align;
        k.size = (cur + align - 1) / align * align;
        k.members.insert(k.members.begin(), fields.begin(), fields.end());
    }
    // (an access of a member that did not fit: through the bytes of the object)
    for (Fn& f : fns_)
        for (Node* n : ir::walk(f.tree))
            ir::visit(*n, [&](auto& k) {
                k.each_child([&](Node*& child) {
                    if (const auto* s = ir::get<ir::Select>(child); s != nullptr && ir::is<ir::This>(s->obj) && s->sym && raw.contains(s->sym.get()))
                        child = raw_access(s->sym->index.value_or(0), child->type);
                });
            });

    // ---- the classes
    std::vector<Node*> types;
    for (const auto& [name, size] : thrown_) {   // the structures thrown or caught: their size and nothing else is known
        ir::ClassDecl c;
        c.name = name.substr(name.rfind("::") == std::string::npos ? 0 : name.rfind("::") + 2);
        c.qname = name;
        c.kind = "struct";
        ir::FieldDecl bytes;
        bytes.sym = ir::make_sym(ir::SymKind::Field, "bytes_", name, false);
        bytes.sym->flags.push_back("pad");
        bytes.type = ir::array_of(ir::class_type("uint1"));
        std::get<ir::ArrayType>(const_cast<ir::Type&>(*bytes.type).body).count = static_cast<std::uint64_t>(size);
        c.members.push_back(mk_.make(std::move(bytes)));
        types.push_back(mk_.make(std::move(c)));
    }
    for (std::size_t i = 0; i < classes_.size(); ++i) {
        Cls& k = classes_[i];
        ir::ClassDecl c;
        c.name = k.leaf;
        c.qname = k.cpp;
        c.kind = "class";
        if (k.base) c.extends = ir::class_type(classes_[*k.base].cpp);
        for (const auto& [b, mdisp] : k.secondary) c.implements.push_back(ir::class_type(classes_[b].cpp));
        bool no_args = false;
        for (const Node* m : k.members)
            if (const auto* md = ir::get<ir::MethodDecl>(m); md != nullptr && md->kind && *md->kind == "ctor" && md->params.empty()) no_args = true;
        if (k.has_ctor && !no_args) c.mods.push_back("default_ctor");
        if (k.first_word) c.mods.push_back("first_word");
        c.members = k.members;
        types.push_back(mk_.make(std::move(c)));
        ++stats_.classes;
    }

    static_objects();
    // ---- the free functions: what the program calls or starts with
    std::set<Va> keep;
    std::function<void(Va)> reach = [&](Va va) {
        if (!keep.insert(va).second) return;
        const auto it = fn_at_.find(va);
        if (it == fn_at_.end() || fns_[it->second].printf) return;
        for (Node* n : ir::walk(fns_[it->second].tree))
            if (const auto* c = ir::get<ir::Call>(n)) {
                if (const auto v = callee(c->target)) reach(*v);
            }
    };
    // (the runtime's start-up code is in the program's text too: what calls `initterm` and the like is not the program's)
    auto startup = [&](const Fn& f) {
        for (const Node* n : ir::walk(f.tree)) {
            if (ir::is<ir::Intrinsic>(n)) return true;
            const auto* c = ir::get<ir::Call>(n);
            const auto* nm = c ? ir::get<ir::Name>(c->target) : nullptr;
            if (nm == nullptr || !nm->sym) continue;
            std::string name = nm->sym->name;
            if (const auto v = callee(c->target))
                if (const auto it = in_.names->find(*v); it != in_.names->end()) name += " " + it->second;
            for (const char* w : {"scrt_", "_initterm", "onexit", "security_init_cookie", "swi", "_cexit", "_c_exit", "_exit", "__p___argc", "_get_initial", "_configure_narrow"})
                if (name.find(w) != std::string::npos) return true;
        }
        return false;
    };
    std::set<Va> called;
    for (const Fn& f : fns_)
        if (!startup(f))
            for (Node* n : ir::walk(f.tree))
                if (const auto* c = ir::get<ir::Call>(n))
                    if (const auto v = callee(c->target)) called.insert(*v);
    std::set<Va> slot_fns;
    for (const Cls& k : classes_)
        for (const Table& t : k.tables) slot_fns.insert(t.slots.begin(), t.slots.end());
    // main: a function nothing calls and no table holds (the one with the most statements, if several)
    Fn* main_fn = nullptr;
    std::size_t best = 0;
    for (Fn& f : fns_) {
        if (f.role != Role::Free || called.contains(f.va) || slot_fns.contains(static_cast<std::uint64_t>(f.va)) || f.printf) continue;
        if (f.name.starts_with("_") || startup(f)) continue;
        const std::size_t size = sizes_[f.va];
        if (size > best) {
            best = size;
            main_fn = &f;
        }
    }
    if (main_fn != nullptr) {
        auto* m = ir::get<ir::MethodDecl>(main_fn->tree);
        m->name = "main";
        m->ret = ir::i32_type();
        const auto cookie = cookie_values_.find(main_fn->name);
        for (Node* n : ir::walk(main_fn->tree))
            if (auto* r = ir::get<ir::Return>(n); r != nullptr) {
                const auto* v = r->expr != nullptr ? ir::get<ir::Name>(strip(r->expr)) : nullptr;
                // (`return 0` after the check: the engine took the check's result for the value of the register)
                if (r->expr == nullptr || (v != nullptr && v->sym && cookie != cookie_values_.end() && cookie->second.contains(v->sym->name))) r->expr = mk_.lit(0, ir::i32_type());
            }
        auto& body = body_list(*m);
        {   // (a `return v` of a variable a call before other calls set: the calls have clobbered the register the engine took v for; main returned what the source says, and the line that follows is it)
            for (std::size_t i = body.size(); i-- > 0;) {
                const auto* r = ir::get<ir::Return>(body[i]);
                if (r == nullptr || r->expr == nullptr) continue;
                const auto* v = ir::get<ir::Name>(strip(r->expr));
                if (v == nullptr || !v->sym) break;
                bool later_call = false;
                for (std::size_t j = i; j-- > 0;) {
                    const auto* e = ir::get<ir::ExprStmt>(body[j]);
                    const auto* a = e != nullptr ? ir::get<ir::Assign>(e->expr) : nullptr;
                    const auto* t = a != nullptr ? ir::get<ir::Name>(strip(a->target)) : nullptr;
                    if (t != nullptr && t->sym && t->sym->name == v->sym->name) break;
                    if (e != nullptr)
                        for (const Node* k : ir::walk(const_cast<Node*>(e->expr)))
                            if (ir::is<ir::Call>(k)) later_call = true;
                }
                if (later_call) const_cast<ir::Return*>(r)->expr = mk_.lit(0, ir::i32_type());
                break;
            }
        }
        body.push_back(mk_.make(ir::Return{mk_.lit(0, ir::i32_type())}));
        while (m->params.size() < 2) {
            ir::Param p;
            const TypeP t = m->params.empty() ? ir::i32_type() : ir::pointer_to(ir::pointer_to(ir::class_type("char")));
            p.sym = ir::make_sym(ir::SymKind::Param, m->params.empty() ? "argc" : "argv", std::nullopt, false, t);
            p.type = t;
            m->params.push_back(mk_.make(std::move(p)));
        }
        reach(main_fn->va);
    }
    for (const Cls& k : classes_)
        for (const Table& t : k.tables)
            if (t.offset == 0)
                for (const std::uint64_t s : t.slots) reach(static_cast<Va>(s));
    for (const Fn& f : fns_)
        if (f.role != Role::Free && f.role != Role::Wrapper) reach(f.va);
    for (const Fn& f : fns_)
        if (keep.contains(f.va) && unwritten_from_.contains(f.name)) ++stats_.std_unwritten;
    // (every function of the program is written: the plain functions the entry does not reach as well, the library's and the start-up code's aside)
    for (const Fn& f : fns_)
        if (f.role == Role::Free && !library_function(f) && !startup(f)) keep.insert(f.va);
    for (Fn& f : fns_) {
        if (f.role != Role::Free || !keep.contains(f.va) || library_function(f) || made_by_objects_.contains(f.va)) continue;
        types.push_back(f.tree);
        ++stats_.free_functions;
    }
    types.insert(types.end(), objects_.begin(), objects_.end());
    for (const Fn& f : fns_)
        if (f.role != Role::Free && f.role != Role::Wrapper) ++stats_.methods;
    // (what became of each function: written, or left out and why -- the program's every function is one or the other)
    for (const Fn& f : fns_) {
        if (f.role == Role::Thunk) stats_.omitted.push_back(f.name + ": a catch's funclet or a thunk (written in the function it belongs to)");
        else if (f.role != Role::Free && f.role != Role::Wrapper) stats_.written.push_back(f.name);
        else if (f.role == Role::Free && keep.contains(f.va) && !library_function(f)) stats_.written.push_back(f.name);
        else if (f.implicit) stats_.omitted.push_back(f.name + ": the destructor the compiler made (the class's source has none)");
        else if (f.role == Role::Wrapper) stats_.omitted.push_back(f.name + ": the compiler's deleting destructor (a destructor's flag test and delete)");
        else if (library_function(f)) stats_.omitted.push_back(f.name + ": the runtime's (operator new and delete, printf's wrapper, a thunk to the library)");
        else stats_.omitted.push_back(f.name + ": the runtime's start-up code");
    }
    // (an address in the program's data: the place in the block. Last, when every analysis that reads an address as the number it
    // is has run -- a class's table, a frame's table of handlers; a class's table stays that number, as the class recovery left it)
    if (block_hi_ != 0) {
        const std::function<void(Node*&)> place = [&](Node*& n) {
            if (n == nullptr) return;
            ir::visit(*n, [&](auto& k) { k.each_child([&](Node*& child) { place(child); }); });
            const auto* l = ir::get<ir::Lit>(n);
            if (l == nullptr || (n->type && is_float(n->type)) || !(std::holds_alternative<std::int64_t>(l->value) || std::holds_alternative<std::uint64_t>(l->value))) return;
            if (const auto v = int_of(n); v && in_block(static_cast<std::uint64_t>(*v)) && !table_addresses_.contains(static_cast<std::uint64_t>(*v)))
                n = block_place(static_cast<std::uint64_t>(*v), n->type);
        };
        for (Node*& t : types) place(t);
        for (Node* g : global_order_)   // (and in what a variable starts with)
            if (auto* v = ir::get<ir::FieldDecl>(g); v->mods.size() == 2) place(v->init);
    }
    // (the globals the program written uses, in the order they were met)
    {
        std::set<std::string> used;
        for (const Node* t : types)
            for (const Node* n : ir::walk(const_cast<Node*>(t)))
                if (const auto* nm = ir::get<ir::Name>(n); nm != nullptr && nm->sym && nm->sym->kind == ir::SymKind::Global) used.insert(nm->sym->name);
        std::vector<Node*> globals;
        for (Node* g : global_order_)
            if (used.contains(ir::get<ir::FieldDecl>(g)->sym->name) || ir::get<ir::FieldDecl>(g)->init != nullptr && ir::get<ir::FieldDecl>(g)->mods.size() == 2) globals.push_back(g);
        if (block_sym_ != nullptr && (used.contains(block_sym_->name) || std::ranges::any_of(globals, [](Node* g) { return !ir::get<ir::FieldDecl>(g)->mods.empty(); })))
            globals.insert(globals.begin(), block_decl());   // (the program's data block, before the globals that are places in it)
        types.insert(types.begin(), globals.begin(), globals.end());
        stats_.globals = globals.size();
    }

    ir::Unit u;
    u.lang = "cpp";
    u.target = ir::CompilerTarget{};
    u.target->pointer = static_cast<std::uint32_t>(pointer_ * 8);
    if (pointer_ == 4 && in_.image != nullptr)   // (a 32-bit program's imports of the system's libraries are called with the callee clearing the stack: stdcall)
        for (const bool delay : {false, true})
            for (const formats::pe::ImportModule& m : in_.image->import_table(delay)) {
                const std::string lib = text::lower(m.module);
                if (lib.starts_with("api-ms-win-crt") || lib.starts_with("ucrtbase") || lib.starts_with("msvc") || lib.starts_with("vcruntime")) continue;
                std::string stem = text::upper(m.module.substr(0, m.module.rfind('.')));
                for (const formats::pe::ImportSymbol& sym : m.symbols) {
                    if (!sym.name) continue;
                    // (the bytes of arguments its declaration gives, when the headers or the library know it: "stdcall:GetTickCount:0")
                    std::optional<std::int64_t> bytes;
                    if (in_.knowledge != nullptr) {
                        bytes = in_.knowledge->declared_argument_bytes(*sym.name);
                        if (!bytes) bytes = in_.knowledge->win32_argument_bytes(stem, *sym.name);
                    }
                    u.imports.push_back("stdcall:" + *sym.name + (bytes && *bytes >= 0 && *bytes % 4 == 0 ? ":" + std::to_string(*bytes) : std::string()));
                }
            }
    if (of_the_time_ && pointer_ == 4)   // ("clears:sub_002290": it removes its own arguments, all it is declared with)
        for (const Fn& f : fns_) {
            const auto* m = f.tree != nullptr && f.role == Role::Free ? ir::get<ir::MethodDecl>(f.tree) : nullptr;
            if (m != nullptr && m->name && f.removes > 0 && f.removes == static_cast<std::int64_t>(m->params.size()) * 4) u.imports.push_back("clears:" + *m->name);
        }
    if (pointer_ == 4 && in_.image != nullptr && in_.import_slots != nullptr) {   // ("direct:GetCursor": no stub `jmp [slot]` is there for it, so its declaration said dllimport)
        std::set<Va> stubs;
        for (const formats::pe::Section& s : in_.image->sections()) {
            if (!s.is_code()) continue;
            const ByteView d = in_.image->section_data(s);
            for (std::size_t i = 0; i + 6 <= d.size(); ++i)
                if (d[i] == 0xFF && d[i + 1] == 0x25) stubs.insert(static_cast<Va>(d[i + 2] | d[i + 3] << 8 | d[i + 4] << 16 | static_cast<std::uint32_t>(d[i + 5]) << 24));
        }
        for (const auto& [slot, name] : *in_.import_slots)
            if (!stubs.contains(slot)) u.imports.push_back("direct:" + name);
    }
    u.path = in_.module;
    u.types = std::move(types);
    out.unit = mk_.make(std::move(u));
    out.stats = stats_;
    return out;
}

// A function of the runtime's the program carries in its own text: operator new and delete, and printf's inline wrapper.
bool Recoverer::library_function(const Fn& f) const {
    if (f.name.starts_with("__2_") || f.name.starts_with("__3_") || f.name.starts_with("__U_") || f.name.starts_with("__V_")) return true;
    // (the C library linked into the program, by the names of the headers the output includes: the library's own takes its place. Only those that keep nothing between calls: a heap or a file is shared with the rest of the library. getenv reads what the start-up code sets, and that is the library's own too)
    static const std::set<std::string> c_library = {
        "isalnum", "isalpha", "iscntrl", "isdigit", "isgraph", "islower", "isprint", "ispunct", "isspace", "isupper", "isxdigit", "tolower", "toupper",
        "abs", "labs", "atoi", "atol", "atof", "strtol", "strtoul", "strtod", "qsort", "bsearch", "getenv",
        "memcpy", "memmove", "memset", "memcmp", "memchr", "strlen", "strcpy", "strncpy", "strcat", "strncat", "strcmp", "strncmp", "strchr", "strrchr", "strstr", "strspn", "strcspn", "strpbrk"};
    return f.printf || !f.thunk_to.empty() || (pointer_ == 4 && f.role == Role::Free && c_library.contains(f.name));
}

Recovered Recoverer::run() {
    Recovered out;
    if (in_.image != nullptr) base_ = in_.image->header().image_base;
    if (in_.image != nullptr && pointer_ == 4) {
        for (const formats::pe::Section& s : in_.image->sections()) {
            if (s.is_code() || s.name == ".rsrc" || s.name == ".reloc" || s.virtual_size == 0) continue;
            const std::uint64_t at = base_ + s.virtual_address, end = at + s.virtual_size;
            if (block_hi_ == 0 || at < block_lo_) block_lo_ = at;
            block_hi_ = std::max(block_hi_, end);
        }
        if (block_hi_ != 0) block_sym_ = ir::make_sym(ir::SymKind::Global, "program_data", std::nullopt, true, ir::make_type(ir::ArrayType{.elem = scalar_of(4, false), .count = (block_hi_ - block_lo_ + 3) / 4}));
    }
    if (in_.classes64 != nullptr) load(*in_.classes64);
    if (in_.classes86 != nullptr) load(*in_.classes86);
    if (classes_.empty() && in_.std_calls == nullptr && !in_.program) return out;
    order_and_name();
    synthesize_bases();
    if (in_.image != nullptr) eh_ = pointer_ == 8 ? symbols::cpp_eh::x64::find(*in_.image) : symbols::cpp_eh::x86::find(*in_.image);
    std::set<Va> handlers;   // (the catches' code: folded into their functions from the L2 as the engine gave it, so theirs is kept as it was)
    for (const symbols::cpp_eh::Function& e : eh_.functions)
        for (const symbols::cpp_eh::TryBlock& t : e.tries)
            for (const symbols::cpp_eh::Handler& h : t.handlers) handlers.insert(static_cast<Va>(pointer_ == 8 ? base_ + h.handler : h.handler));
    std::map<std::string_view, std::size_t> places;   // (a function at two places is a tree each)
    for (const auto& [va, name] : *in_.by_va) ++places[name];
    for (const auto& [va, name] : *in_.by_va) {
        const auto t = in_.trees->find(name);
        if (t == in_.trees->end() || t->second == nullptr) continue;
        Fn f;
        f.name = name;
        f.va = va;
        f.tree = in_.trees_given && places.at(name) == 1 ? t->second : ir::clone(*in_.arena, t->second);
        if (in_.texts != nullptr)   // (the decompiler's C of it: what a function the typed tree cannot write is left as)
            if (const auto text = in_.texts->find(name); text != in_.texts->end()) ir::get<ir::MethodDecl>(f.tree)->text = text->second;
        // (a parameter in a register no convention names -- `in_edi`, the description's -- is the register the body reads as `unaff_EDI`:
        // the engine keeps the two apart, and the body read a variable nothing set)
        if (auto* m = ir::get<ir::MethodDecl>(f.tree)) {
            std::map<std::string, ir::Param*> by_register;
            for (Node* pn : m->params)
                if (auto* prm = ir::get<ir::Param>(pn); prm != nullptr && prm->sym && prm->sym->name.starts_with("in_") && prm->sym->name.size() == 6) {
                    std::string reg = prm->sym->name.substr(3);
                    for (char& ch : reg) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
                    by_register.emplace("unaff_" + reg, prm);   // (a register the convention keeps: EBX, ESI, EDI)
                    by_register.emplace("in_" + reg, prm);      // (one it does not: EAX, ECX, EDX)
                }
            // (kept as the body declares it, and started at the parameter: statements copied elsewhere still name it)
            if (!by_register.empty())
                for (Node* st : body_list(*m))
                    if (auto* l = ir::get<ir::Local>(st); l != nullptr && l->sym && l->init == nullptr)
                        if (const auto it = by_register.find(l->sym->name); it != by_register.end()) {
                            const TypeP lt = l->type ? l->type : l->sym->type;
                            l->init = mk_.cast(mk_.name(it->second->sym, it->second->type ? it->second->type : lt), lt);
                        }
        }
        // (a variable is declared with its type: the symbol that names it is given it where it has none)
        for (Node* n : ir::walk(f.tree))
            if (const auto* l = ir::get<ir::Local>(n); l != nullptr && l->sym && !l->sym->type) l->sym->type = l->type;
        // (a call of a function by its symbol alone -- an import -- is a call of a Name, as a call of the program's own functions is)
        for (Node* n : ir::walk(f.tree))
            if (auto* c = ir::get<ir::Call>(n); c != nullptr && c->target == nullptr && c->sym && c->sym->kind == ir::SymKind::Function && c->form == ir::CallForm::Default) {
                c->target = mk_.name(c->sym, ir::any_type());
                c->sym = nullptr;
            }
        if (handlers.contains(va)) f.pristine = ir::clone(*in_.arena, f.tree);
        fn_at_[va] = fns_.size();
        name_va_[name] = va;
        fns_.push_back(std::move(f));
    }
    // (a 32-bit function no call of the program reaches -- its address is handed on, to the runtime's array loops -- that reads ECX
    // before it gives it a value takes its object there: ECX is its first parameter, as a direct call would have made it)
    if (pointer_ == 4) {
        std::set<Va> called;
        for (const Fn& f : fns_)
            for (Node* n : ir::walk(f.tree))
                if (const auto* c = ir::get<ir::Call>(n))
                    if (const auto v = callee(c->target)) called.insert(*v);
        for (Fn& f : fns_) {
            if (called.contains(f.va)) continue;
            auto* m = ir::get<ir::MethodDecl>(f.tree);
            if (m == nullptr) continue;
            std::vector<Node*>& body = body_list(*m);
            const auto local = std::find_if(body.begin(), body.end(), [](const Node* st) {
                const auto* l = ir::get<ir::Local>(st);
                return l != nullptr && l->sym && l->sym->name == "in_ECX" && l->init == nullptr;
            });
            if (local == body.end()) continue;
            const auto* l = ir::get<ir::Local>(*local);
            ir::Param p;
            p.sym = l->sym;
            p.type = l->type;
            body.erase(local);
            const TypeP t = p.type;
            m->params.insert(m->params.begin(), mk_.make(std::move(p), t));
        }
    }
    if (const auto dump = env::get("CB_CPP_L2_DUMP"))
        for (const Fn& f : fns_)
            if (dump->find(f.name) != std::string::npos)
                for (const Node* st : ir::statements(ir::get<ir::MethodDecl>(f.tree)->body)) std::fprintf(stderr, "cpp_l2: %s: %s\n", f.name.c_str(), shape(st, 0).c_str());
    if (in_.image != nullptr) {
        for (const symbols::cpp_eh::Function& e : eh_.functions) {
            if (pointer_ == 8) eh_at_[static_cast<Va>(base_ + e.begin)] = &e;
            else eh_by_info_[e.info] = &e;
            for (const symbols::cpp_eh::TryBlock& t : e.tries)
                for (const symbols::cpp_eh::Handler& h : t.handlers)
                    if (const auto it = fn_at_.find(static_cast<Va>(pointer_ == 8 ? base_ + h.handler : h.handler)); it != fn_at_.end()) fns_[it->second].role = Role::Thunk;   // (a catch: written in its function)
        }
    }
    if (env::get("CB_CPP_L2_TRACE").value_or("") == "6")
        for (const auto& [va, name] : *in_.names)
            if (name.find("basic_string") != std::string::npos) std::fprintf(stderr, "cpp_l2: named %llx %s\n", static_cast<unsigned long long>(va), name.c_str());
    for (const auto& [va, name] : *in_.names) sanitized_va_.emplace(name, va);
    if (in_.by_va != nullptr)
        for (const auto& [va, name] : *in_.by_va) name_va_.emplace(name, va);   // (a function the program names that is not written here: a library's: by the name the engine gave its calls)   // (the engine writes a decorated name with every character that is no part of an identifier as `_`)
    if (in_.std_calls != nullptr)
        for (const auto& [decorated, how] : *in_.std_calls) {
            std::string id;
            for (const char ch : decorated) id.push_back(word_char(ch) || ch == '|' ? ch : '_');
            std_by_id_[id] = how;
        }
    if (false)
        std::fprintf(stderr, "cpp_l2: %zu names, %zu decorated, %zu of them by the engine's spelling\n", in_.names->size(), static_cast<std::size_t>(std::count_if(in_.names->begin(), in_.names->end(), [](const auto& e) { return e.second.starts_with("?"); })), sanitized_va_.size());
    slots_and_decls();
    assign_roles();
    open_lists();
    gather_frame_objects();
    outline_inlined_constructors();
    finish_roles();
    return assemble();
}

}  // namespace

Recovered recover(const Input& in) { return Recoverer(in).run(); }

}  // namespace cb::decompile::cpp_l2
