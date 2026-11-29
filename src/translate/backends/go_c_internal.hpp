// translate/backends/go_c_internal.hpp -- what the modules of the Go back end's C rule set share and nobody else needs: the program (`Program`: its
// tables, the pointer forms, types) and the writer of one function (`Writer`).
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "core/arena.hpp"
#include "translate/backends/go_c.hpp"
#include "translate/ir.hpp"

namespace cb::translate::backends::go_c::detail {

using go_emit::kAdd, go_emit::kAnd, go_emit::kAtom, go_emit::kCmp, go_emit::kLow, go_emit::kMul, go_emit::kOr, go_emit::kUnary;
using Lines = std::vector<std::string>;

// A pointer's Go form: `*T` (it points at one object) or `[]T` (it is indexed, stepped, or points into an array).
enum class Cls { Object, Span };

// An expression's Go text and its C type. `bare` marks a number written as an untyped Go constant (it takes the type its place wants). `as_span`
// is the text of the same pointer as a slice where it has one (`&a[i]` is also `a[i:]`).
struct Code {
    std::string text;
    ir::TypeP type;
    int prec = kAtom;
    bool bare = false;
    std::string as_span;
};

// ---- reading the tree (go_c_program.cpp)
const ir::PtrType* as_ptr(const ir::TypeP& type);
const ir::ArrayType* as_array(const ir::TypeP& type);
const ir::PrimType* as_prim(const ir::TypeP& type);
bool is_ptr(const ir::TypeP& type);
bool is_array(const ir::TypeP& type);
bool is_integer(const ir::TypeP& type, bool char_signed);
bool is_float(const ir::TypeP& type);
bool is_signed(const ir::TypeP& type, bool char_signed);
unsigned bits_of(const ir::TypeP& type);                   // an integer type's width (long as the unit's target says)
const ir::Node* strip(const ir::Node* node);               // without Paren and without the front end's implicit casts
const ir::Node* strip_paren(const ir::Node* node);
bool has_mod(const std::vector<std::string>& mods, std::string_view mod);
bool is_null(const ir::Node* node);                        // NULL: the null literal, or an integer constant 0 as a pointer

// Library functions the runtime knows (`printf`, `malloc` ...); the name is what the front end gives the Call's symbol.
enum class Lib { None, Printf, Puts, Putchar, Malloc, Calloc, Free, Strlen, Strcmp, Strcpy, Memset, Memcpy, Abs, Math1, Math2, Exit, Atoi };
Lib lib_of(std::string_view name);

// ---- the pointer forms of a program (go_c_analysis.cpp)
class PointerForms {
public:
    // Reads every function; throws Decline for a use no Go form holds.
    void read(const std::vector<const ir::MethodDecl*>& functions, const std::map<std::string, const ir::MethodDecl*>& by_name, bool char_signed);
    Cls cls(const std::string& key) const;
    // The keys of the pointer variables a value may come from (a name, a field, a call's result, either side of a `?:`).
    static std::vector<std::string> keys_of(const ir::Node* e, std::string_view function);

private:
    void walk(const ir::Node* node, std::string_view function, bool value_used);
    void demand(const ir::Node* e, std::string_view function);
    void flow(const std::vector<std::string>& to, const ir::Node* from, std::string_view function);
    void unite(const std::string& a, const std::string& b);
    std::string find(const std::string& key) const;
    bool pointerish(const ir::TypeP& type) const { return is_ptr(type) || (is_array(type) && is_ptr(as_array(type)->elem)); }

    std::map<std::string, const ir::MethodDecl*> by_name_;
    mutable std::map<std::string, std::string> parent_;
    std::set<std::string> span_;            // keys that must be slices
    std::set<std::string> object_only_;     // keys that receive the address of one variable
    std::map<std::string, std::string> why_;
    bool char_signed_ = true;
};

// ---- the program
class Program {
public:
    Program(Arena& arena, std::span<ir::Node* const> units, std::string main);
    Program(const Program&) = delete;
    Program& operator=(const Program&) = delete;

    std::string write();

    // types
    std::string gtype(const ir::TypeP& type, Cls cls = Cls::Object) const;   // a C type as Go writes it (Decline for one it has no word for)
    std::string record_name(const ir::TypeP& type) const;
    const ir::ClassDecl* record(const ir::TypeP& type) const;
    Cls cls(const std::string& key) const { return forms_.cls(key); }
    bool char_signed() const { return char_signed_; }
    const ir::MethodDecl* function(std::string_view name) const;
    std::string function_name(std::string_view name) const;                  // the Go name of a C function (the C main is main_)
    void need_math() { math_ = true; }
    Arena& arena() { return arena_; }
    std::string field_key(std::string_view owner, std::string_view field) const { return "F:" + std::string(owner) + "." + std::string(field); }

private:
    friend class Writer;
    void read_units();
    Lines record_text(const ir::ClassDecl& cd) const;
    Lines global_text(const ir::FieldDecl& f);
    Lines function_text(const ir::MethodDecl& fn);

    Arena& arena_;
    std::vector<ir::Node*> units_;
    std::string main_name_;
    std::vector<const ir::ClassDecl*> records_;
    std::vector<const ir::FieldDecl*> globals_;
    std::vector<const ir::MethodDecl*> functions_;           // those with a body
    std::map<std::string, const ir::MethodDecl*> by_name_;   // every function declared, with its body if it has one
    std::map<std::string, const ir::ClassDecl*> record_by_qname_;
    PointerForms forms_;
    bool char_signed_ = true;
    bool math_ = false;
    std::vector<std::string> hoisted_;                        // package-level text of the functions' static locals
};

// ---- one function's Go text (go_c_stmt.cpp, go_c_expr.cpp)
class Writer {
public:
    Writer(Program& program, const ir::MethodDecl* fn);   // a function; none: the expressions of a package-level variable

    Lines function();   // the whole `func ... { ... }`
    Code global_value(const ir::Node* init, const ir::TypeP& type, Cls cls);   // a package-level variable's initial value

private:
    struct Target {
        bool loop = false;
    };

    // statements
    void stmts(std::span<ir::Node* const> list, Lines& out, std::size_t depth);
    void suite(const ir::Suite& s, Lines& out, std::size_t depth);
    void stmt(const ir::Node* s, Lines& out, std::size_t depth);
    void local(const ir::Local& k, Lines& out, std::size_t depth);
    void expr_stmt(const ir::Node* e, Lines& out, std::size_t depth);
    void if_stmt(const ir::If& k, Lines& out, std::size_t depth, const std::string& lead);
    void while_stmt(const ir::While& k, Lines& out, std::size_t depth);
    void do_while(const ir::DoWhile& k, Lines& out, std::size_t depth);
    void for_stmt(const ir::For& k, Lines& out, std::size_t depth);
    void switch_stmt(const ir::Switch& k, Lines& out, std::size_t depth);
    void return_stmt(const ir::Return& k, Lines& out, std::size_t depth);
    void assign_cond(const std::string& lv, const ir::Cond& k, const ir::TypeP& type, Lines& out, std::size_t depth, bool ret);
    std::string simple(const ir::Node* e);              // an expression statement as one Go simple statement
    std::string simple_list(const std::vector<ir::Node*>& list);   // the updates of a for loop: one statement, or a parallel assignment
    std::string local_name(const ir::Sym& sym) const;
    bool terminates(const ir::Node* s) const;
    bool terminates(const std::vector<ir::Node*>& list) const;
    void find_reads(const ir::Node* node, bool discarded);
    void find_labels(const ir::Node* node);
    void check_gotos(const ir::Node* node);

    // expressions
    Code value(const ir::Node* e);                      // the C value
    Code cond(const ir::Node* e);                       // the C value as a condition (Go bool)
    Code binary(const ir::Binary& b, const ir::Node& n);
    Code unary(const ir::Unary& u, const ir::Node& n);
    Code cast(const ir::Cast& c, const ir::Node& n);
    Code call(const ir::Call& c, const ir::Node& n);
    Code library(Lib lib, const ir::Call& c, const ir::Node& n);
    Code printf_call(const ir::Call& c, std::size_t format_at, bool to_buffer);
    Code literal(const ir::Lit& l, const ir::TypeP& type);
    Code aggregate(const ir::Node& n);
    Code array_value(const ir::NewArray& a, const ir::TypeP& type);
    Code assign_value(const ir::Assign& a);
    std::string assign_text(const ir::Assign& a);
    std::string incdec_text(const ir::Unary& u);
    Code incdec_value(const ir::Unary& u);
    std::string lvalue(const ir::Node* target);
    Code pointer_value(const ir::Node* e, Cls want);    // a pointer-typed value in the form `want`
    Cls class_of(const ir::Node* e) const;
    Code convert(Code c, const ir::TypeP& to, const ir::Node* source = nullptr);
    Code typed(Code c);                                 // a bare number with its type spelled out
    std::string go_type(const ir::TypeP& t, const ir::Node* slot = nullptr) const;
    std::string iife(const std::string& type_text, const std::string& body) const;
    std::optional<std::int64_t> fold(const ir::Node* e) const;   // an integer constant, as the bits of its type (a 64-bit unsigned is its two's complement)
    std::string int_text(std::int64_t bits, const ir::TypeP& type) const;   // those bits as the decimal text of the type's value
    std::string var_key(const ir::Sym& sym) const;
    Code natural(const ir::Node* e);
    std::string args_text(const ir::Call& c, const std::vector<ir::TypeP>& params, const std::string& callee);
    bool continues_here(const ir::Node* node) const;
    bool pure(const ir::Node* e) const;
    std::string wrap(const Code& c, int min_prec) const { return go_emit::wrap(c.text, c.prec, min_prec); }
    void note_read(std::string_view name) { reads_.insert(std::string(name)); }

    Program& p_;
    const ir::MethodDecl* fn_;
    std::string fn_name_;
    std::set<std::string> reads_;                       // locals the body reads (Go refuses the ones it never does)
    std::set<std::string> labels_used_;
    std::map<std::string, std::string> statics_;        // a static local's name here -> its package-level name
    std::map<const ir::Local*, std::string> declared_;
    bool has_goto_ = false;
    std::size_t temps_ = 0;
};

}  // namespace cb::translate::backends::go_c::detail
