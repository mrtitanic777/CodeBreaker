// translate/rules/java_csharp_pass.hpp -- the pass of the Java to C# rule set, shared by the files that make it up (java_csharp*.cpp).
//
// Pass is one run of the rule set (java_csharp.hpp): its members are written in the files named for what they rewrite -- the program (java_csharp.cpp),
// declarations, statements, boxes that may hold a null, local and inner classes, enums and lambdas, expressions and calls, and types. The free functions
// here are the facts the files share: the tables of library classes and the small questions about a node or a type.
#pragma once

#include "translate/rules/java_csharp.hpp"

#include <algorithm>
#include <cctype>
#include <functional>
#include <map>
#include <optional>
#include <unordered_map>
#include <unordered_set>

#include "core/text.hpp"
#include "translate/backends/jmodel.hpp"

namespace cb::translate::rules::java_csharp {

namespace jcs {

using ir::Node;
using ir::TypeP;
namespace text = cb::text;
namespace apimap = cb::java::apimap;
namespace jmodel = cb::translate::backends::jmodel;

struct Declined {
    std::string kind;
    std::string why;
};

inline bool has(const std::vector<std::string>& v, std::string_view x) { return std::find(v.begin(), v.end(), x) != v.end(); }
inline bool library_name(std::string_view q) { return q.starts_with("java.") || q.starts_with("javax."); }
// (Hashtable is the one map that has no order)
inline bool ordered(std::string_view qname) { return qname != "java.util.Hashtable"; }

// A functional interface as a .NET delegate: the delegate, and how its type arguments come from the interface's.
using TArgs = std::vector<TypeP>;
struct Delegate {
    std::string_view generic;
    TArgs (*arguments)(TArgs);
};

// ---- the small questions (java_csharp_tables.cpp)

Node* strip(Node* e);
const std::string* qual(const TypeP& t);
bool string_lit(Node* e);
bool null_lit(Node* e);
bool is_java_string(const TypeP& t);
bool integral(const TypeP& t);
std::vector<Node*> body_statements(const ir::Suite& body);
// The nodes of a member, leaving out the bodies of classes declared inside it.
std::vector<Node*> own_nodes(Node* root);

// ---- the tables (java_csharp_tables.cpp)

const TypeP& char_type();
std::optional<ir::Prim> box_prim(std::string_view q);
bool is_box(const TypeP& t);
const std::unordered_map<std::string_view, std::string_view>& class_table();
const std::unordered_map<std::string_view, std::pair<std::string_view, std::size_t>>& generic_table();
const TypeP& obj_type();
const std::unordered_map<std::string_view, Delegate>& function_table();
std::optional<std::pair<std::string_view, std::size_t>> functional_method(std::string_view q);
const std::unordered_map<std::string, std::string>& family_table();
bool throwable_method(std::string_view name);
std::optional<std::string_view> object_method(std::string_view name, std::size_t arity);
std::string param_key(const TypeP& p);
std::string dotnet_class(std::string_view name);

// ---- what several files of the pass use

ir::SymP renamed(const ir::SymP& s, const std::string& name);   // (java_csharp_declarations.cpp)
bool is_null_box(const TypeP& t);                               // (java_csharp_nulls.cpp)
TypeP null_box(const TypeP& t);
TypeP plain_box(const TypeP& t);
bool map_get(const Node* x);
bool division_is_safe(Node* divisor);                           // (java_csharp_expressions.cpp)

// ---- making nodes -------------------------------------------------------------------------------------------------------------

class Make {
public:
    explicit Make(Arena& arena) : arena_(arena) {}
    Arena& arena() { return arena_; }

    Node* type_name(const TypeP& t) { return ir::make(arena_, ir::TypeName{}, t); }
    Node* type_name(const std::string& cls) { return type_name(ir::class_type(cls)); }
    ir::SymP method(const std::string& name, std::optional<std::string> owner = std::nullopt, bool is_static = false) {
        return ir::make_sym(ir::SymKind::Method, name, std::move(owner), is_static);
    }
    Node* call(Node* target, const std::string& name, std::vector<Node*> args, const TypeP& type, bool is_static = false) {
        return ir::make(arena_, ir::Call{.target = target, .sym = method(name, std::nullopt, is_static), .args = std::move(args)}, type);
    }
    Node* static_call(const std::string& cls, const std::string& name, std::vector<Node*> args, const TypeP& type) {
        auto sym = method(name, cls, true);
        return ir::make(arena_, ir::Call{.target = type_name(cls), .sym = sym, .args = std::move(args)}, type);
    }
    Node* field(Node* obj, const std::string& name, const TypeP& type, bool is_static = false) {
        return ir::make(arena_, ir::Select{.obj = obj, .sym = ir::make_sym(ir::SymKind::Field, name, std::nullopt, is_static, type)}, type);
    }
    Node* cast(const TypeP& to, Node* x) { return ir::make(arena_, ir::Cast{.x = x}, to); }
    Node* text(const std::string& s) { return ir::make(arena_, ir::Lit{.value = s}, ir::class_type("System.String")); }
    Node* number(std::int64_t v) { return ir::make(arena_, ir::Lit{.value = v}, ir::i32_type()); }
    Node* null() { return ir::make(arena_, ir::Lit{.value = std::monostate{}}, ir::null_type()); }
    Node* boolean(bool v) { return ir::make(arena_, ir::Lit{.value = v}, ir::bool_type()); }
    Node* name(const ir::SymP& s, const TypeP& t) { return ir::make(arena_, ir::Name{.sym = s}, t); }
    Node* expr_stmt(Node* e) { return ir::make(arena_, ir::ExprStmt{.expr = e}); }
    Node* block(std::vector<Node*> stmts) { return ir::make(arena_, ir::Block{.stmts = std::move(stmts)}); }
    Node* assign(Node* target, Node* value) { return ir::make(arena_, ir::Assign{.target = target, .value = value}, target->type); }
    Node* unsupported(const std::string& kind, const std::string& why) {
        return ir::make(arena_, ir::Unsupported{.kind = kind, .raw = why});
    }

private:
    Arena& arena_;
};

// ---- the templates: C# expression text with holes, read into L2 -----------------------------------------------------------------

// The holes of one template: `{t}`, `{out}`, `{*}`, `{N}`, `{Np}`, `{sN}`; each key gives the node (or nodes, for `{*}`) it stands for.
using HoleFn = std::function<std::vector<Node*>(const std::string& key)>;

// ---- the pass ---------------------------------------------------------------------------------------------------------------------

class Pass {
public:
    Pass(Arena& arena, const apimap::Registry& registry) : mk_(arena), arena_(arena), registry_(registry) {}

    Result run(std::span<Node* const> units);

private:
    // ---- the program
    void index(Node* class_node);
    ir::ClassDecl* class_named(const std::string& q) const {
        const auto it = classes_.find(q);
        return it == classes_.end() ? nullptr : it->second;
    }
    ir::ClassDecl* base_of(const ir::ClassDecl& c) const {
        const std::string* q = qual(c.extends);
        return q != nullptr ? class_named(*q) : nullptr;
    }
    bool overrides_base(const ir::ClassDecl& c, const ir::MethodDecl& m) const;
    // A method's Java name (rewrite_class gives it its C# one: what overrides what is read by the Java names).
    std::string jname(const ir::MethodDecl& m) const {
        const auto it = java_names_.find(&m);
        return it != java_names_.end() ? it->second : m.name.value_or("");
    }
    bool closeable(const ir::ClassDecl& c) const;
    void prepare(std::vector<Node*>& classes);
    std::optional<std::string> refused_class(ir::ClassDecl& c);

    // ---- classes in methods, anonymous classes, inner classes
    struct Hoisted {
        ir::ClassDecl* decl = nullptr;
        std::vector<std::pair<std::string, TypeP>> captures;   // the locals it reads from the methods around it, by name
        std::vector<ir::SymP> fields;                          // their fields, cap_NAME
        std::string delegate_method;                           // an anonymous class of a library functional interface: its one method
        TypeP delegate_type;
    };
    void prepare_local_classes(std::span<Node* const> units, std::vector<Node*>& classes);
    void find_local_captures();
    void add_capture_fields();
    void prepare_inner_classes(const std::vector<Node*>& classes);
    bool is_a(const ir::ClassDecl* c, const std::string& q) const;
    TypeP own_type(const std::string& qname) const;
    bool reaches_outer(const ir::ClassDecl& c) const;
    const Hoisted* hoisted(const ir::ClassDecl& c) const;
    bool has_captures(const ir::ClassDecl& c) const;
    bool needs_outer(const ir::ClassDecl& c) const { return c.qname && inner_.contains(*c.qname); }
    Node* outer_path(const std::string& qname);
    Node* this_node(Node* e);
    Node* new_inner(Node* e, const ir::ClassDecl& c);
    bool base_construction_is_closed(const ir::ClassDecl* base) const;

    // ---- enums of objects: a class of JEnum, each constant a static field made in order
    const std::vector<std::string>* object_enum(const std::string& q) const {
        const auto it = object_enums_.find(q);
        return it == object_enums_.end() ? nullptr : &it->second;
    }
    void enum_members(ir::ClassDecl& c);
    Node* enum_call(Node* e);
    Node* enum_scrutinee(Node* scrutinee, std::vector<Node*>& cases);

    // ---- lambdas of the program's interfaces
    const ir::MethodDecl* single_abstract(const ir::ClassDecl& start) const;
    void prepare_lambda_classes();
    Node* as_interface(Node* fn, const TypeP& face);

    // ---- declarations
    void rewrite_class(ir::ClassDecl& c);
    std::vector<std::string> class_mods(const ir::ClassDecl& c) const;
    std::vector<std::string> access(const std::vector<std::string>& mods, const ir::ClassDecl& c) const;
    bool is_const(const ir::FieldDecl& f) const;
    std::vector<std::string> field_mods(const ir::FieldDecl& f, const ir::ClassDecl& c) const;
    std::vector<std::string> method_mods(const ir::MethodDecl& m, const ir::ClassDecl& c) const;
    std::vector<std::string> method_mods_plain(const ir::MethodDecl& m, const ir::ClassDecl& c) const;
    std::string method_name(const ir::MethodDecl& m, const ir::ClassDecl& c) const;
    std::optional<std::string> member_name(const ir::Sym& s) const;   // the C# name, where it is not the Java one
    std::vector<Node*> arrange_members(ir::ClassDecl& c);

    // ---- statements
    void suite(ir::Suite& s);
    Node* stmt_node(Node* s);          // one statement in place of one
    void stmts(std::vector<Node*>& list);
    std::vector<Node*> stmt(Node* s);  // the statements one becomes
    void loop_with_labels(Node* loop, const std::string& label, bool continues);
    std::vector<Node*> try_stmt(Node* s);
    std::vector<Node*> using_stmt(std::span<Node* const> resources, Node* body);
    bool jumps_out(Node* n, int loops, std::set<std::string> labels, int switches = 0) const;

    // ---- expressions
    Node* expr(Node* e);
    Node* call(Node* e, bool statement);
    Node* library_call(Node* e);
    Node* select(Node* e);
    Node* new_object(Node* e);
    Node* binary(Node* e);
    Node* concat(Node* e);
    Node* string_of(Node* a);
    Node* method_ref(Node* e);
    void check_lambda(Node* e);
    void raw_lambda_params(ir::Lambda& l, const TypeP& face);
    Node* fill(const std::string& tmpl, Node* call_node, const ir::Call& call);
    struct Row {
        std::optional<apimap::Mapping> mapping;
        const apimap::TargetMap* raw = nullptr;
    };
    Row lookup(const ir::Call& call) const;
    void record(const ir::SymP& sym, Node* init);
    std::optional<std::string> concrete(Node* e) const;
    std::string_view list_limit(Node* e) const;
    void check_list_change(const ir::Call& call) const;
    Node* jlib(const std::string& name, std::vector<Node*> args, const TypeP& type);

    // ---- boxes that may hold a null
    void prepare_boxed_nulls(const std::vector<Node*>& classes);
    bool may_be_null(Node* e) const;
    Node* kept(Node* e);
    Node* to(Node* e, const TypeP& t);
    Node* update(Node* e);

    // ---- types
    TypeP cs(const TypeP& t);
    void retype(Node* root);
    void note_runtime(Node* root);

    Make mk_;
    Arena& arena_;
    const apimap::Registry& registry_;
    std::unordered_map<std::string, ir::ClassDecl*> classes_;
    std::set<std::string> runtime_;
    ir::ClassDecl* cls_ = nullptr;
    std::unordered_map<const ir::FieldDecl*, bool> moved_;
    std::unordered_map<std::string, std::vector<Node*>> prologue_;
    std::unordered_set<std::string> prologue_done_;
    std::unordered_map<const ir::MethodDecl*, std::string> java_names_;   // a method renamed -> its Java name
    bool catches_negative_size_ = false;                     // whether the program catches NegativeArraySizeException
    std::map<std::pair<std::string, std::string>, std::string> concrete_;
    std::unordered_set<std::string> stored_arrays_;
    bool list_over_array_ = false;
    int try_helpers_ = 0;
    std::map<std::string, std::pair<bool, bool>> labels_;   // a label -> its uses (break, continue)
    TypeP ret_;                                              // the result of the method (or lambda) whose body is rewritten
    TypeP yield_type_;                                       // the result of the switch expression whose arm is rewritten
    std::vector<Node*> java_;                                // the Java units (copies)
    std::map<std::string, Hoisted> hoisted_;                 // the classes hoisted out of methods, by qualified name
    std::unordered_map<const Node*, ir::ClassDecl*> hoist_of_;   // a class declared in a method or anonymous (its ClassDecl) -> its hoisted copy
    std::unordered_map<const Node*, std::string> refused_;   // a class that could not be hoisted (its ClassDecl node) -> why
    std::unordered_map<const ir::ClassDecl*, std::string> refused_decl_;   // a class that could not be carried -> why
    std::unordered_map<const Node*, std::string> capture_names_;   // a read of a captured local -> the field (cap_x) or parameter (cap_x_arg)
    std::unordered_map<const Node*, std::set<std::string>> via_field_;   // a New that hands on captures the class making it holds
    std::unordered_set<const Node*> before_base_;            // a New in a constructor's base call (its captures are the parameters)
    std::unordered_map<std::string, ir::SymP> inner_;        // an inner class that holds its outer instance -> its outer_ field
    std::map<std::string, const ir::MethodDecl*> lambda_interfaces_;   // an interface of the program lambdas are made for -> its one method
    std::map<std::string, std::vector<std::string>> object_enums_;   // an enum of objects -> its constants, in order
    std::unordered_set<const Node*> null_reads_;             // reads of a box that may be null
    std::unordered_set<const Node*> read_as_is_;             // ... and those of them that are not read as a number
};

}  // namespace jcs

}  // namespace cb::translate::rules::java_csharp
