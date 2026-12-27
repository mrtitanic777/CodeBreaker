// translate/frontends/swift/lower_internal.hpp -- the class behind lower.hpp. Its parts: lower_types.cpp (types and the functions made for
// them), lower_expr.cpp, lower_calls.cpp (calls, closures, the prelude's own calls), lower_stmt.cpp (statements, patterns, functions).
#pragma once

#include <deque>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "core/error.hpp"
#include "translate/frontends/swift/lower.hpp"

namespace cb::translate::frontends::swift {

namespace ty = typed;
using N = ir::Node*;

struct Lower {
    Lower(Arena& a, Sema& s, const LowerOptions& o) : arena(a), sema(s), options(o) {}
    ir::Node* program();

    Arena& arena;
    Sema& sema;
    const LowerOptions options;

    // ---- L2 nodes
    N make(auto kind, ir::TypeP type = {}) { return ir::make(arena, std::move(kind), std::move(type)); }
    static ir::TypeP prim(ir::Prim p) { return ir::prim_type(p); }
    static ir::TypeP named(const std::string& n) { return ir::class_type(n); }
    static ir::TypeP ptr(ir::TypeP to) { return ir::make_type(ir::PtrType{.to = std::move(to)}); }
    static ir::TypeP void_ptr() { return ptr(ir::void_type()); }
    static ir::TypeP int_() { return prim(ir::Prim::I32); }
    static ir::TypeP long_() { return prim(ir::Prim::I64); }
    static ir::TypeP bool_() { return prim(ir::Prim::Bool); }
    N name(const std::string& n, ir::TypeP t) { return make(ir::Name{.sym = ir::make_sym(ir::SymKind::Local, n, std::nullopt, false, t)}, t); }
    N num(std::int64_t v, ir::TypeP t = int_()) { return make(ir::Lit{.value = v}, std::move(t)); }
    N null(ir::TypeP t) { return make(ir::Lit{.value = std::int64_t{0}}, std::move(t)); }
    N field(N object, const std::string& f, ir::TypeP t) { return make(ir::Select{.obj = object, .sym = ir::make_sym(ir::SymKind::Field, f, std::nullopt, false, t)}, t); }
    N deref(N p);
    N address(N place);
    N cast(N x, ir::TypeP t) { return x->type == t ? x : make(ir::Cast{.x = x}, t); }
    N binary(const std::string& op, N a, N b, ir::TypeP t) { return make(ir::Binary{.op = op, .left = a, .right = b}, std::move(t)); }
    N unary(const std::string& op, N a, ir::TypeP t) { return make(ir::Unary{.op = op, .x = a}, std::move(t)); }
    N not_(N a) { return unary("!", a, int_()); }
    N call(const std::string& f, std::vector<N> args, ir::TypeP result);
    N call_pointer(N f, std::vector<N> args, ir::TypeP result);
    N function_name(const std::string& f) { return name(f, void_ptr()); }

    // ---- types
    std::string key(ty::Type t);                                   // equal for types with the same C form (labels do not count)
    ir::TypeP ctype(ty::Type t);
    std::string tag_of(ty::Type t);                                // the number a type's C names end in
    enum class Shape { Trivial, Counted /*a pointer sw_retain and sw_release know, or null*/, Held /*a struct with such in it*/ };
    Shape shape(ty::Type t);
    enum class EnumForm { Not, Plain /*an int*/, Pointer /*Optional of a pointer: null is none*/, Any /*Optional of a protocol: no box is none*/, Tagged };
    EnumForm enum_form(ty::Type t);
    static bool is(ty::Type t, std::string_view prelude) { return t->form == ty::TypeForm::Nominal && t->nominal->of_prelude && t->nominal->name == prelude; }
    static bool is_optional(ty::Type t) { return is(t, "Optional"); }
    static bool is_class(ty::Type t) { return t->form == ty::TypeForm::Nominal && t->nominal->kind == TypeKind::Class; }
    static bool is_void(ty::Type t) { return t->form == ty::TypeForm::Tuple && t->args.empty(); }
    static bool is_never(ty::Type t) { return prim_of(t) == ty::Prim::Never; }
    static ty::Prim prim_of(ty::Type t) { return t->form == ty::TypeForm::Nominal ? t->nominal->prim : ty::Prim::None; }
    static bool is_existential(ty::Type t) { return t->form == ty::TypeForm::Existential; }
    ir::TypeP result_type(ty::Type t) { return is_void(t) || is_never(t) ? ir::void_type() : ctype(t); }
    std::string class_struct(ty::Type t);                          // the struct behind a class's pointer
    std::string field_name(ty::Type t, std::size_t i);
    ty::Type field_type(ty::Type t, std::size_t i);
    N payload(N value, ty::Type t, std::size_t c, std::size_t i);  // the i-th value of a tagged enumeration's case
    ir::TypeP function_pointer(ty::Type f);                        // a closure's code
    std::string box_struct(ty::Type t);                            // an object that holds one value
    std::string descriptor(ty::Type t);                            // the sw_type of a value: `&` it
    std::string buffer_descriptor(ty::Type element);
    std::string copy_function(ty::Type t);
    std::string drop_function(ty::Type t);
    std::string show_function(ty::Type t);                         // (sw_string** out, const void* value, int debug)
    std::string equal_function(ty::Type t);                        // (const void*, const void*)
    std::string hash_function(ty::Type t);                         // (const void*)
    std::string table(ty::Type t, ty::Type existential);           // the functions a value of the protocols calls
    std::string dynamic_table(ty::Type existential);               // its number, for sw_find_table
    std::string witness_thunk(ty::Type t, const ty::Requirement& r);
    std::string function_adapter(const ty::Function* f);           // a function as a closure's code
    std::string string_literal(const std::string& text);
    std::string global_place(const ty::Global* g, bool& direct);   // direct: the variable's name; else a function that gives its address
    std::string type_name(ty::Type t);

    std::map<std::string, std::string> tags;
    std::map<std::string, ir::TypeP> ctypes;
    std::map<std::string, Shape> shapes;
    std::map<std::string, std::string> made;                       // the functions and tables made, by what they are for
    std::map<std::string, std::string> literals;
    std::vector<std::pair<std::string, ty::Type>> described;       // the types with a descriptor: (name, type)
    std::vector<std::pair<std::string, ty::Type>> dynamic_tables;
    std::set<std::string> class_ready;
    std::unordered_map<const ty::Function*, std::string> function_names;
    std::unordered_map<const ty::Closure*, std::string> closure_names;
    std::unordered_map<const ty::Global*, std::string> global_names;
    std::vector<std::pair<std::string, ty::Type>> kept_globals;
    std::deque<std::function<void()>> work;                        // bodies still to be written
    int next = 0;

    std::vector<N> structs, variables, functions;                  // the unit's parts
    void add_struct(const std::string& n, const char* kind, const std::vector<std::pair<std::string, ir::TypeP>>& fields);
    void add_variable(const std::string& n, ir::TypeP type, N init, bool constant = false);
    void fill_descriptor(const std::string& name, ty::Type t);

    // ---- the function being written
    enum class Hold { Direct, Address /*the name is a pointer to it*/, Box };
    struct Held {
        N node = nullptr;                                          // Direct: the place; else the pointer
        Hold hold = Hold::Direct;
    };
    struct Cleanup {
        enum class Kind { Drop, Weak, Release, Defer } kind = Kind::Drop;
        N place = nullptr;
        ty::Type type = nullptr;
        const ty::Body* body = nullptr;
    };
    struct Scope {
        std::vector<Cleanup> items;
        bool barrier = false;                                      // what is inside runs only sometimes: it may not take what is outside
    };
    struct Target {
        std::string label;
        std::size_t depth = 0;
        bool used = false;
    };
    struct Leave {
        std::optional<std::string> name;
        Target* on_break = nullptr;
        Target* on_continue = nullptr;                             // null: not a loop
        Target* on_fallthrough = nullptr;
        bool only_named = false;                                   // `outer: if`: only `break outer` leaves it
    };
    struct Writing {
        std::vector<N> locals;
        std::vector<N>* out = nullptr;
        std::vector<Scope> scopes;
        std::vector<Leave> leaves;
        std::vector<Target*> catches;                              // where an error goes; none: out of the function
        std::unordered_map<const ty::Variable*, Held> places;
        const void* owner = nullptr;                               // the function or closure
        const ty::Function* function = nullptr;
        ty::Type result = nullptr;
        ir::TypeP result_type;
        bool dead = false;                                         // nothing after this runs
    };
    Writing* w = nullptr;
    template <class F> void writing(const std::string& fname, ir::TypeP result, std::vector<N> params, F&& body);   // makes a function
    N param(const std::string& n, ir::TypeP t) { return make(ir::Param{.sym = ir::make_sym(ir::SymKind::Param, n, std::nullopt, false, t), .type = t}); }

    void emit(N statement) {
        if (!w->dead) w->out->push_back(statement);
    }
    void run(N expression) { emit(make(ir::ExprStmt{.expr = expression})); }
    void set(N place, N value) { run(make(ir::Assign{.target = place, .value = value}, place->type)); }
    N fresh(ir::TypeP t, std::string_view hint = "t");             // a new local
    N keep(N value, std::string_view hint = "t");                  // stored in a new local
    static bool atom(N x);                                         // may be written twice
    N once(N x) { return atom(x) ? x : keep(x); }
    template <class F> std::vector<N> block(F&& f);                // the statements f writes
    template <class F> void if_(N condition, F&& then) {
        auto body = block(std::forward<F>(then));
        emit(make(ir::If{.cond = condition, .then = std::move(body)}));
    }
    template <class F, class G> void if_else(N condition, F&& then, G&& otherwise);
    void label(const Target& t);
    std::string new_label() { return "L" + std::to_string(++next); }
    void jump(Target& t);                                          // lets go what the target's place does not have, and goes there
    void jump_if(N condition, Target& t);

    // ---- values: a node, and whether it is this function's to give away (then its place is among the clean-ups until someone takes it)
    struct Value {
        N node = nullptr;
        bool owned = false;
        N holder = nullptr;                                        // what the clean-up lets go: the node, or what it was read out of
    };
    void open(bool barrier = false) { w->scopes.push_back({.barrier = barrier}); }
    void close();                                                  // lets go what the scope holds
    void let_go(const Cleanup& c);
    void unwind(std::size_t depth);                                // writes the clean-ups down to a depth, and keeps them
    Value own(N value, ty::Type t);                                // a given value: kept in a local, let go at the scope's end
    N take(Value v, ty::Type t);                                   // a value of one's own: moved if it can be, else copied
    void retain(N place, ty::Type t);
    void drop(N place, ty::Type t);
    void store(N place, N owned, ty::Type t);                      // what was there is let go
    N zero(ty::Type t);
    N ending(const ir::TypeP& result);
    void clear(N place);
    N addressable(N value) { return is_place(value) ? value : keep(value); }
    static bool is_place(N x);

    Value value(const ty::Expr* e);
    N owned(const ty::Expr* e) { return take(value(e), e->type); }
    N plain(const ty::Expr* e) { return value(e).node; }
    void discard(const ty::Expr* e);
    std::vector<Value> values(const std::vector<const ty::Expr*>& list);   // in order: one that a later one could change is copied first
    bool quiet(const ty::Expr* e);                                 // it changes nothing
    bool settled(const ty::Expr* e);                               // nothing changes it
    bool trusted(const ty::Function* f);                           // the prelude's, and given no function to call: it changes nothing it is not given
    void freeze(const ty::Expr* target);                           // works out now what a place is found by, where doing so changes something
    std::unordered_map<const ty::Expr*, Value> frozen;
    using Later = std::vector<std::function<void()>>;              // what is to be written back once the place has been used
    N place(const ty::Expr* e, Later& later, bool brief = false);  // brief: used at once, and by nothing that could let its object go
    void finish(Later& later);
    bool stable(const ty::Expr* e);                                // a place that nothing but this function can change
    Value steady(const ty::Expr* e);                               // a value that stays as it is while other code runs
    void assign(const ty::Expr* target, const ty::Expr* value);
    void update(const ty::UpdateE& u);
    void append(N text, const std::vector<const ty::Expr*>& parts);   // to a String's place
    N flag(const ty::Expr* e);                                     // a Bool, its temporaries gone
    std::string box_descriptor(ty::Type t);
    N weak_pointer(N v, ty::Type t);
    N from_weak(N object, ty::Type t);
    N new_box(const ty::Variable* v, N owned);
    N zero_result();
    Held& held(const ty::Variable* v);
    N variable(const ty::Variable* v);                             // its place
    void declare(const ty::Variable* v, N owned);                  // null: zeros
    Value primitive(const ty::Expr* e, const ty::PrimitiveE& p);
    Value arithmetic(ty::Op op, N a, N b, ty::Type t, const ty::Expr* right);
    N number(N v, ty::Type from, ty::Type to, bool truncates);
    Value access(const ty::Expr* e, const ty::AccessE& a);
    Value convert(const ty::Expr* e, const ty::ConvertE& c);
    N erase(Value v, ty::Type from, ty::Type to);
    N wrap(N owned, ty::Type optional);
    N has(N optional, ty::Type t);                                 // whether it is not nil
    N inside(N optional, ty::Type t);                              // what it holds
    N make_case(ty::Type t, std::size_t c, std::vector<N> owned);
    N case_of(N value, ty::Type t);                                // its case's number
    Value cast_to(const ty::Expr* e, const ty::CastE& c);
    N is_type(N value, ty::Type from, ty::Type to);
    N as_type(N value, ty::Type from, ty::Type to);                // owned; after is_type
    Value describe(const ty::Expr* of, bool debug);
    Value join(const ty::JoinE& j);
    N class_of(N object);                                          // its sw_type
    N value_address(N any);                                        // where an existential's value is

    // ---- calls (lower_calls.cpp)
    std::string function(const ty::Function* f);                   // its C name; its body is written later
    void write_function(const ty::Function* f, const std::string& cname);
    N self_argument(const ty::Expr* self, const ty::Function* f, Later& later, bool others_quiet = true);
    N code_of(const ty::Function* f, N self);                      // what a class's object does for a method; null: `f` itself
    Value call_with(const ty::Function* f, const ty::Expr* self, const std::vector<const ty::Expr*>& args, bool dynamic, bool throws);
    Value call_requirement(const ty::Requirement& r, const ty::Expr* self, const std::vector<const ty::Expr*>& args, bool throws);
    Value call_function(const ty::Expr* e, const ty::CallE& c);
    Value initialise(const ty::Expr* e, const ty::CallE& c);
    std::vector<N> arguments(const std::vector<const ty::Expr*>& args, Later& later, bool careful);
    Value given(N call, ty::Type t, bool throws, Later* later = nullptr);   // a call's result
    void look_for_error();
    std::vector<ty::Variable*> captures(const ty::Uses& uses, const void* owner);
    std::vector<ty::Variable*> captures_of(const ty::Function* f);
    std::vector<N> capture_params(const ty::Function* f);
    std::vector<N> capture_arguments(const ty::Function* f);
    Value closure(const ty::Expr* e, const ty::Closure& c);
    Value function_value(const ty::Expr* e, const ty::FunctionE& f);
    Value intrinsic(const ty::Expr* e, const ty::IntrinsicE& i);
    static bool boxed(const ty::Variable* v) { return v->in_closure && !v->constant && !v->global && !v->by_address && !v->parameter; }
    static bool by_pointer(const ty::Variable* v) { return v->by_address && !v->constant; }   // a closure holds where it is
    ir::TypeP captured_type(const ty::Variable* v);
    void find_boxes(const ty::Body& body);
    void find_boxes(const ty::Expr* e);
    std::unordered_set<const ty::Function*> looked_in;
    void capture(N closure_struct, const std::vector<ty::Variable*>& list);
    void open_captures(N closure_struct, const std::vector<ty::Variable*>& list);
    std::string closure_descriptor(const std::string& k, const std::vector<ty::Variable*>& held, ty::Type self);
    std::unordered_map<const ty::Variable*, std::string> top_names;
    std::unordered_map<const ty::Function*, std::vector<ty::Variable*>> captured;

    // ---- statements (lower_stmt.cpp)
    void body(const ty::Body& b);
    void statement(const ty::Stmt& s);
    void conditions(const std::vector<ty::Condition>& list, Target& otherwise);
    using Bindings = std::vector<std::pair<const ty::Variable*, N>>;
    void match(const ty::Pattern* p, N value, Target& otherwise, Bindings& bind);   // `value` is lent
    std::vector<std::pair<const ty::Variable*, N>> copies(const Bindings& b);
    void bind(const Bindings& b);
    void bind_pattern(const ty::Pattern* p, N owned);
    void loop(const ty::Stmt& s, const std::function<void(Target& end, Target& next)>& head, const ty::Body& b, const std::function<void(Target& end)>& tail = nullptr);
    void range(const ty::Stmt& s, const ty::RangeS& r);
    void for_(const ty::Stmt& s, const ty::ForS& f);
    void switch_(const ty::Stmt& s, const ty::SwitchS& k);
    void do_(const ty::Stmt& s, const ty::DoS& d);
    void guard(const ty::GuardS& g);
    void if_statement(const ty::Stmt& s, const ty::IfS& i);
    void return_(const ty::Expr* e);
    void return_self();                                            // from an initialiser
    void raise();                                                  // sw_error is set: to whoever catches it
    void leave_function(N result);
    Target here() { return {new_label(), w->scopes.size()}; }
};

// Calls `f(const ty::Expr*)` for each expression in one and in the bodies under it, closures' bodies too.
void walk(const ty::Expr* e, const std::function<void(const ty::Expr*)>& f);
void walk(const ty::Body& body, const std::function<void(const ty::Expr*)>& f);
std::string readable(std::string_view text);                       // a name as part of a C name

template <class F> std::vector<N> Lower::block(F&& f) {
    std::vector<N> out;
    std::vector<N>* before = std::exchange(w->out, &out);
    const bool dead = w->dead;
    f();
    w->out = before;
    w->dead = dead;
    return out;
}
template <class F, class G> void Lower::if_else(N condition, F&& then, G&& otherwise) {
    auto a = block(std::forward<F>(then));
    auto b = block(std::forward<G>(otherwise));
    emit(make(ir::If{.cond = condition, .then = std::move(a), .orelse = std::move(b)}));
}
template <class F> void Lower::writing(const std::string& fname, ir::TypeP result, std::vector<N> params, F&& body) {
    Writing mine;
    std::vector<N> out;
    mine.out = &out;
    mine.result_type = result;
    Writing* before = std::exchange(w, &mine);
    open();
    body();
    close();
    w = before;
    std::vector<N> all = std::move(mine.locals);
    all.insert(all.end(), out.begin(), out.end());
    if (result->kind() != "void" && (out.empty() || ir::get<ir::Return>(out.back()) == nullptr)) all.push_back(ending(result));   // (never reached; C wants one)
    functions.push_back(make(ir::MethodDecl{.sym = ir::make_sym(ir::SymKind::Method, fname, std::nullopt, true, result), .name = fname, .kind = "function", .params = std::move(params), .ret = result, .body = std::move(all), .mods = {"static"}}));
}

}  // namespace cb::translate::frontends::swift
