// translate/frontends/swift/sema_internal.hpp -- the class behind sema.hpp. Its parts: sema_types.cpp (declarations, types, conformances),
// sema_calls.cpp (which function a call means, type arguments), sema_expr.cpp, sema_stmt.cpp (statements, patterns, bodies).
#pragma once

#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

#include "core/error.hpp"
#include "translate/frontends/swift/lexer.hpp"
#include "translate/frontends/swift/sema.hpp"

namespace cb::translate::frontends::swift {

namespace ty = typed;

// What the names of types mean at a place.
struct TypeNames {
    std::map<std::string, ty::Type, std::less<>> known;   // the type parameters
    ty::Type self = nullptr;
    const ty::Nominal* in = nullptr;                      // the type or protocol the place is in
};

struct Sema::Impl {
    Impl(Arena& arena, std::vector<Source> sources);

    Arena& arena;
    std::vector<Source> sources;
    std::string_view file;                                // the file being read, for messages

    [[noreturn]] void fail(Position at, const std::string& message) const { syntax_error(file, at, message); }

    // ---- types (sema_types.cpp)
    std::map<std::vector<std::uintptr_t>, ty::Type> types;
    std::vector<ty::Nominal*> nominals;
    std::map<std::string, ty::Nominal*, std::less<>> top_types;
    std::map<std::string, const AliasDecl*, std::less<>> top_aliases;
    std::multimap<std::string, const Decl*, std::less<>> top_functions;
    std::unordered_map<const Decl*, const Source*> source_of;
    std::map<std::pair<ty::Type, std::string>, ty::Type> associated;
    std::set<std::pair<ty::Type, std::string>> associating;
    std::unordered_map<ty::Type, ty::Layout*> layouts;
    std::set<const Decl*> overridden;                     // methods and properties a class below replaces
    std::unordered_map<const TypeDecl*, const Source*> source_of_type;

    ty::Type make(ty::Ty t);
    ty::Type nominal(const ty::Nominal* n, std::vector<ty::Type> args = {});
    ty::Type prelude(std::string_view name, std::vector<ty::Type> args = {});
    ty::Type tuple(std::vector<ty::Type> elements, std::vector<std::string> labels = {});
    ty::Type function(std::vector<ty::Type> params, ty::Type result, bool throws, std::vector<bool> inout = {});
    ty::Type existential(std::vector<const ty::Nominal*> protocols);
    ty::Type metatype(ty::Type of);
    ty::Type variable(std::string name);
    ty::Type dependent(ty::Type of, std::string name);
    ty::Type optional(ty::Type of) { return prelude("Optional", {of}); }
    ty::Type void_() { return tuple({}); }
    ty::Type int_() { return prelude("Int"); }
    ty::Type bool_() { return prelude("Bool"); }
    ty::Type string_() { return prelude("String"); }
    ty::Type double_() { return prelude("Double"); }
    ty::Type error_() { return existential({protocol_named("Error")}); }

    static bool is(ty::Type t, std::string_view prelude_name);
    static bool is_optional(ty::Type t) { return is(t, "Optional"); }
    static bool is_void(ty::Type t) { return t->form == ty::TypeForm::Tuple && t->args.empty(); }
    static bool is_never(ty::Type t) { return prim(t) == ty::Prim::Never; }
    static ty::Prim prim(ty::Type t) { return t->form == ty::TypeForm::Nominal ? t->nominal->prim : ty::Prim::None; }
    static bool is_number(ty::Type t) { return ty::is_integer(prim(t)) || ty::is_float(prim(t)); }
    static bool is_class(ty::Type t) { return t->form == ty::TypeForm::Nominal && t->nominal->kind == TypeKind::Class; }
    static bool open(ty::Type t);                         // whether a type parameter is still in it

    void collect(const Source& source);
    ty::Nominal* declare(const TypeDecl& d, const Decl& at, ty::Nominal* outer, const Source& source);
    void add_members(ty::Nominal& n, const std::vector<const Decl*>& members, const TypeDecl* extension, const Source& source);
    void find_overridden();
    ty::Nominal* top_level = nullptr;                     // holds, as statics, the top level's variables with `get`, `willSet` or `didSet`; null: there are none
    ty::Nominal* nominal_named(const Type& t);            // of an extension
    const ty::Nominal* protocol_named(std::string_view name) const;
    ty::Nominal* syntactic_base(const ty::Nominal& n);    // the class it extends, by name

    ty::Type resolve(const Type& t, const TypeNames& names);
    ty::Type resolve_open(const Type& t);                 // its type parameters may be left out
    ty::Type resolve_name(const Type& at, const NamedType& t, const TypeNames& names);
    ty::Type find_type(const std::string& name, const TypeNames& names, const std::vector<const Type*>& args, Position at);   // null: no such type
    ty::Type member_type(ty::Type of, const std::string& name, Position at);   // null: it has none
    ty::Type infer_associated(ty::Type of, const std::string& name);
    TypeNames names_of(ty::Type t);                       // inside the type
    TypeNames names_in(const ty::Member& m, ty::Type self);
    ty::Type substitute(ty::Type t, const std::map<std::string, ty::Type, std::less<>>& known, Position at = {});
    bool unify(ty::Type param, ty::Type arg, std::map<std::string, ty::Type, std::less<>>& known);

    ty::Type base_class(ty::Type t);
    bool derives(ty::Type t, ty::Type base);
    std::vector<const ty::Nominal*> protocols_of(ty::Type t);   // all it conforms to, those they refine too
    void add_protocols(const ty::Nominal* p, std::vector<const ty::Nominal*>& out);
    bool conforms(ty::Type t, const ty::Nominal* p);
    bool requirements_hold(const std::vector<Requirement>& where, const TypeNames& names);
    ty::Layout& layout(ty::Type t);
    ty::Type case_value(ty::Type t, std::size_t c);

    // ---- members
    struct Found {
        const ty::Member* member = nullptr;
        ty::Type self = nullptr;                          // the type it is found in: the class above that has it, or the type itself for a protocol's
        int distance = 0;                                 // 0: its own; more: of a base or a protocol
    };
    std::vector<Found> members(ty::Type t, std::string_view name, bool of_type);
    std::optional<std::uint32_t> field_index(ty::Type t, const ty::Member* m);

    // ---- functions
    using Key = std::tuple<const void*, ty::Type, std::string, std::vector<ty::Type>>;
    std::map<Key, ty::Function*> functions;
    struct Pending {
        TypeNames names;
        const swift::Body* body = nullptr;
        const std::vector<Param>* params = nullptr;
        const Source* source = nullptr;
        ty::Type result_syntax = nullptr;
        std::string setter_param;
        bool checked = false;
        bool memberwise = false;
    };
    std::unordered_map<const ty::Function*, Pending> pending;
    std::map<std::pair<const void*, ty::Type>, ty::Global*> globals;
    struct GlobalPlace {
        TypeNames names;
        const VariableBinding* binding = nullptr;
        const Source* source = nullptr;
    };
    std::unordered_map<const ty::Global*, GlobalPlace> global_places;
    std::unordered_map<const ty::Global*, const ty::Expr*> global_values;
    std::map<std::pair<ty::Type, std::uint32_t>, const ty::Expr*> field_values;
    std::uint32_t next_id = 0;

    const Source* source_of_member(const ty::Member& m) const;
    ty::Function* instance(const Decl* d, const FunctionDecl& f, const ty::Member* m, ty::Type self, const TypeNames& names, std::vector<ty::Type> args);
    ty::Function* accessor(const ty::Member& m, ty::Type self, std::string_view kind);   // null: it has none
    ty::Function* stored_accessor(const ty::Member& m, ty::Type self, std::string_view kind);   // of a stored property a class below replaces, or of one that replaces it
    ty::Function* init_without_values(ty::Type class_type);      // a class's `init()` nobody wrote
    ty::Function* inherited_init(ty::Type class_type, const ty::Function* of_base);
    ty::Global* global(const ty::Member& m, ty::Type self);
    std::map<ty::Type, std::vector<ty::Requirement>> requirement_lists;
    const std::vector<ty::Requirement>& requirements_of(ty::Type existential);
    const ty::Function* witness(ty::Type type, const ty::Requirement& r);
    ty::Type property_type(const ty::Member& m, ty::Type self);
    void add_self(ty::Function& f);
    void check_function(ty::Function& f);
    ty::Function* main_function();
    std::vector<ty::Function*> all_functions();

    // ---- the place being checked
    using Named = std::variant<ty::Variable*, ty::Function*>;
    struct Place {   // a function or a closure whose body is being read
        ty::Function* function = nullptr;
        ty::Closure* closure = nullptr;
        ty::Type result = nullptr;                        // null: a closure's, still to be found
        bool throws = false;
        int catches = 0;                                  // inside a `do` with a `catch` for everything, or `try?`
        int tries = 0;
        const void* owner() const { return function != nullptr ? static_cast<const void*>(function) : closure; }
        ty::Uses& uses() const { return function != nullptr ? function->uses : closure->uses; }
    };
    std::vector<Place> places;
    std::vector<std::multimap<std::string, Named, std::less<>>> scopes;
    TypeNames names;
    std::map<std::string, ty::Variable*, std::less<>> top_variables;   // of the program's top level
    bool init_called = false;                             // whether an initialiser has called another
    std::unordered_map<const Expr*, ty::Variable*> chained;   // what an `x?` stands for inside its chain
    std::vector<std::vector<ty::Variable*>> shorthand;        // `$0`, `$1` of the closures being read
    std::vector<bool> closure_throws;                         // whether the closures being read let an error out
    int depth = 0;

    struct Scoped {   // a block's names
        explicit Scoped(Impl& i) : impl(i) { impl.scopes.emplace_back(); }
        ~Scoped() { impl.scopes.pop_back(); }
        Scoped(const Scoped&) = delete;
        Scoped& operator=(const Scoped&) = delete;
        Impl& impl;
    };
    // Reads something at another place of the program: a function's body, a default value.
    template <class F> auto elsewhere(const Source* source, TypeNames there, F&& read) {
        struct Back {
            Impl& i;
            std::string_view file;
            TypeNames names;
            std::vector<std::multimap<std::string, Named, std::less<>>> scopes;
            std::vector<std::vector<ty::Variable*>> shorthand;
            ~Back() {
                i.file = file;
                i.names = std::move(names);
                i.scopes = std::move(scopes);
                i.shorthand = std::move(shorthand);
            }
        } back{*this, file, std::move(names), std::move(scopes), std::move(shorthand)};
        if (source != nullptr) file = source->file;
        names = std::move(there);
        scopes.clear();
        scopes.emplace_back();
        shorthand.clear();
        return read();
    }

    ty::Variable* new_variable(std::string name, ty::Type type, bool constant);
    void bind(const std::string& name, Named what) { scopes.back().emplace(name, what); }
    std::vector<Named> lookup(std::string_view name) const;
    const ty::Expr* use(ty::Variable* v, Position at);
    void use(ty::Function* f);
    const ty::Expr* self_value(Position at);               // null: there is none here
    ty::Type self_type() const { return names.self; }

    // ---- expressions (sema_expr.cpp)
    template <class Form> const ty::Expr* node(Position at, ty::Type type, Form form) { return arena.make<ty::Expr>(ty::Expr{at, type, std::move(form)}); }
    const ty::Expr* check(const Expr& e, ty::Type expected = nullptr);
    const ty::Expr* check_form(const Expr& e, ty::Type expected);
    const ty::Expr* check_to(const Expr& e, ty::Type type) { return coerce(check(e, type), type); }
    const ty::Expr* coerce(const ty::Expr* e, ty::Type to);          // an error where it does not fit
    const ty::Expr* try_coerce(const ty::Expr* e, ty::Type to);      // null where it does not fit
    std::string mismatch(ty::Type is, ty::Type wanted) const;
    const ty::Expr* opened(const ty::Expr* e);                       // what a `T!` holds; anything else as it is
    bool is_place(const ty::Expr* e, bool for_writing) const;
    void want_place(const ty::Expr* e, Position at);
    const ty::Expr* name(const Expr& e, const NameExpr& n, ty::Type expected);
    const ty::Expr* member(const Expr& e, const MemberExpr& m, ty::Type expected);
    const ty::Expr* implicit_member(const Expr& e, const std::string& name, ty::Type expected);
    const ty::Expr* read_member(Position at, const ty::Expr* object, ty::Type of, const Found& found, bool super);
    const ty::Expr* static_member(Position at, ty::Type of, const std::string& name, ty::Type expected);   // null: none
    const ty::Expr* subscript(const Expr& e, const SubscriptExpr& s, ty::Type expected);
    const ty::Expr* binary(const Expr& e, const BinaryExpr& b, ty::Type expected);
    const ty::Expr* operate(Position at, const std::string& op, const ty::Expr* left, const ty::Expr* right, ty::Type expected);
    const ty::Expr* user_operator(Position at, const std::string& op, std::vector<const ty::Expr*> args, ty::Type expected);   // null: none fits
    const ty::Expr* equal(Position at, const ty::Expr* left, const ty::Expr* right);
    const ty::Expr* assign(const Expr& e, const AssignExpr& a);
    const ty::Expr* closure(const Expr& e, const ClosureExpr& c, ty::Type expected);
    const ty::Expr* closure(const Expr& e, const ClosureExpr& c, ty::Type expected, bool parts);
    struct NamesParts { std::size_t closure; };             // thrown at a `$1` in a closure that is given one tuple
    const ty::Expr* array(const Expr& e, const ArrayLiteral& a, ty::Type expected);
    const ty::Expr* dictionary(const Expr& e, const DictionaryLiteral& d, ty::Type expected);
    const ty::Expr* pick_init(Position at, ty::Type type, std::string_view label, std::vector<const ty::Expr*> args);
    const ty::Expr* cast(const Expr& e, const CastExpr& c);
    const ty::Expr* branches(const Expr& e, const BranchExpr& b, ty::Type expected);   // `if` or `switch` as a value
    const Expr* only_value(const swift::Body& body);       // what a body of one expression gives; null: it is not such a body
    struct Ends {                                          // where the branches of such a value end
        ty::Type expected = nullptr;
        std::vector<ty::Expr*> made;                       // each an assignment whose place is still to be told
    };
    Ends* ends = nullptr;                                  // of the block that is read next
    void last_of_branch(const Stmt& s, ty::Body& out, Ends& all);
    const ty::Expr* chain(const Expr& e, const Expr& link, ty::Type expected);
    const ty::Expr* describe(const ty::Expr* e, bool debug = false);
    std::optional<ty::Type> as_type(const Expr& e);        // the type an expression names
    const ty::Expr* from_literal(const Expr& e, ty::Type wanted);   // of a type of the program's own that says it can be written so; null: it is not one
    static bool literal(const Expr& e);                    // its type is its surroundings' to say
    static bool literal_float(const Expr& e);
    const Expr* open_link(const Expr& e) const;

    // ---- calls (sema_calls.cpp)
    struct Candidate {
        const Decl* decl = nullptr;
        const FunctionDecl* function = nullptr;
        const ty::Member* member = nullptr;
        ty::Function* local = nullptr;
        ty::Type self = nullptr;
        int distance = 0;
        const ty::Expr* object = nullptr;
        bool super = false;
    };
    struct Matched {
        std::vector<std::vector<const Argument*>> args;    // for each parameter
        std::vector<bool> given;
    };
    struct Chosen {
        const ty::Expr* call = nullptr;
        int cost = 0;
    };
    const ty::Expr* call(const Expr& e, const CallExpr& c, ty::Type expected);
    const ty::Expr* pick(Position at, const std::string& name, const std::vector<Candidate>& candidates, const std::vector<Argument>& args, std::uint32_t trailing, ty::Type expected,
                         const std::vector<const Type*>& type_args = {});
    std::optional<Matched> match(const std::vector<Param>& params, const std::vector<Argument>& args, std::uint32_t trailing, bool subscript) const;
    Chosen apply(Position at, const Candidate& c, const Matched& m, ty::Type expected, const std::vector<const Type*>& type_args);
    Chosen apply(Position at, const Candidate& c, const Matched& m, ty::Type expected, const std::vector<const Type*>& type_args, bool as_double, bool& guessed);
    struct Mark {   // where the reading is, to come back to when a guess does not fit
        std::size_t places, scopes, shorthand, closure_throws;
        std::string_view file;
        TypeNames names;
        int depth;
    };
    Mark mark() const;
    void back_to(const Mark& m);
    const ty::Expr* default_value(const Param& p, ty::Type type, const Source* source, const TypeNames& there);
    const ty::Expr* call_value(Position at, const ty::Expr* value, const std::vector<Argument>& args, ty::Type expected);
    const ty::Expr* initialise(Position at, ty::Type type, const std::vector<Argument>& args, std::uint32_t trailing, ty::Type expected);
    const ty::Expr* memberwise(Position at, ty::Type type, const std::vector<Argument>& args);   // null: the arguments are not its fields
    const ty::Expr* convert_number(Position at, ty::Type type, const std::vector<Argument>& args);   // null: not a number's conversion
    const ty::Expr* make_case(Position at, ty::Type type, const ty::Member& m, const std::vector<Argument>& args);
    const ty::Expr* intrinsic(Position at, const std::string& name, const NameExpr& n, const std::vector<Argument>& args, ty::Type expected);   // null: none
    const ty::Expr* print(Position at, const std::vector<Argument>& args, bool debug);
    const ty::Expr* finish_call(Position at, ty::CallE c, ty::Type type);
    const ty::Expr* assign_self(Position at, const ty::Expr* self, const ty::Expr* made);   // `self.init(...)` of a struct
    static int cost_of(const ty::Expr* e);
    std::string signature(const Candidate& c) const;

    // ---- statements (sema_stmt.cpp)
    ty::Body block(const swift::Body& body);
    void statement(const Stmt& s, ty::Body& out);
    void declaration(Position at, const Decl& d, ty::Body& out);
    ty::Function* local_function(const Decl& d, const FunctionDecl& f, const TypeNames& inside);
    ty::Function* local_instance(ty::Function* generic, const std::vector<ty::Type>& args);
    struct LocalPlace {                                    // where a function with type parameters stands inside another
        std::vector<Place> places;
        std::vector<std::multimap<std::string, Named, std::less<>>> scopes;
        std::vector<std::vector<ty::Variable*>> shorthand;
        TypeNames names;
    };
    std::unordered_map<const ty::Function*, LocalPlace> local_places;
    void declare_local_functions(const swift::Body& body);
    void check_local(const Decl& d, ty::Function* f);
    std::unordered_map<const Decl*, ty::Function*> locals;
    std::vector<ty::Condition> conditions(const std::vector<Condition>& list);
    const ty::Pattern* pattern(const Pattern& p, ty::Type type);
    const ty::Pattern* case_pattern(const Pattern& p, const CasePattern& c, ty::Type type);
    void rebind(const ty::Pattern* p, const ty::Variable* from, ty::Variable* to);
    const ty::Pattern* test(Position at, const Expr& value, ty::Type type);
    template <class Form> const ty::Pattern* pattern_node(Position at, ty::Type type, Form form) { return arena.make<ty::Pattern>(ty::Pattern{at, type, std::move(form)}); }
    template <class Form> const ty::Stmt* stmt_node(Position at, Form form, std::optional<std::string> label = std::nullopt) {
        return arena.make<ty::Stmt>(ty::Stmt{at, std::move(label), std::move(form)});
    }
    void for_statement(const Stmt& s, const ForStmt& f, ty::Body& out);
    void switch_statement(const Stmt& s, const SwitchStmt& w, ty::Body& out);
    void do_statement(const Stmt& s, const DoStmt& d, ty::Body& out);
    void can_throw(Position at, bool needs_try);
};

bool has_modifier(const Decl& d, std::string_view word);
std::string_view attribute(const Decl& d, std::string_view name);
bool same_member(const ty::Member& a, const ty::Member& b);    // the one overrides the other
bool has_accessors(const VariableBinding& b);                   // `{ get }`, `{ didSet }`
bool unwraps_itself(const Type* t);                            // `T!`
std::vector<std::string> generic_names(const FunctionDecl& f);   // its type parameters: those it names, and one for each `some P`

}  // namespace cb::translate::frontends::swift
