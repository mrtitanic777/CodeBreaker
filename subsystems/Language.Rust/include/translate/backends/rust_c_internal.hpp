// translate/backends/rust_c_internal.hpp -- what the modules of the Rust back end's C rule set share and nobody else needs: the program (`Program`: its
// tables and types) and the writer of one function (`Writer`).
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/arena.hpp"
#include "translate/backends/c_tree.hpp"
#include "translate/backends/rust_c.hpp"
#include "l2/ir.hpp"

namespace cb::translate::backends::rust_c::detail {

using Lines = std::vector<std::string>;

// How tightly Rust's operators bind (a Code's `prec`): an operand looser than its operator is parenthesised.
inline constexpr int kLow = 0, kOr = 1, kAnd = 2, kCmp = 3, kBitOr = 4, kBitXor = 5, kBitAnd = 6, kShift = 7, kAdd = 8, kMul = 9, kCast = 10, kUnary = 11, kAtom = 12;

// An expression's Rust text and its C type.
struct Code {
    std::string text;
    ir::TypeP type;
    int prec = kAtom;
};

// ---- reading the tree (c_tree.hpp)
using c_tree::as_ptr, c_tree::as_array, c_tree::as_prim, c_tree::is_ptr, c_tree::is_array, c_tree::is_bool, c_tree::is_integer,
    c_tree::is_float, c_tree::is_signed, c_tree::bits_of, c_tree::strip_paren, c_tree::has_mod, c_tree::is_null, c_tree::Lib,
    c_tree::lib_of;   // (c_tree.hpp)


class Program {
public:
    Program(Arena& arena, std::span<ir::Node* const> units, std::string main);
    Program(const Program&) = delete;
    Program& operator=(const Program&) = delete;

    std::string write();

    std::string rtype(const ir::TypeP& type) const;          // a C type as Rust writes it (Decline for one it has no word for)
    std::string record_name(const ir::TypeP& type) const;
    const ir::ClassDecl* record(const ir::TypeP& type) const;
    bool char_signed() const { return char_signed_; }
    const ir::MethodDecl* function(std::string_view name) const;
    std::string function_name(std::string_view name) const;  // the Rust name of a C function (the C main is main_)
    Arena& arena() { return arena_; }

private:
    friend class Writer;
    void read_units();

    Arena& arena_;
    std::vector<ir::Node*> units_;
    std::string main_name_;
    std::vector<const ir::ClassDecl*> records_;
    std::vector<const ir::FieldDecl*> globals_;
    std::vector<const ir::MethodDecl*> functions_;           // those with a body
    std::map<std::string, const ir::MethodDecl*> by_name_;
    std::map<std::string, const ir::ClassDecl*> record_by_qname_;
    bool char_signed_ = true;
    std::vector<std::string> hoisted_;                        // package-level text of the functions' static locals
};

// ---- one function's Rust text (rust_c_stmt.cpp, rust_c_expr.cpp)
class Writer {
public:
    Writer(Program& program, const ir::MethodDecl* fn);   // a function; none: the expressions of a package-level variable
    virtual ~Writer() = default;

    virtual Lines function();
    Code global_value(const ir::Node* init, const ir::TypeP& type);

protected:   // (what is virtual, a rule set for another kind of C says its own way: rust_native.cpp, the decompiler's)
    struct Target {
        bool loop = false;                  // a loop (a switch is not)
        std::string label;                  // 'l1
        std::string cont;                   // 'c1: the block whose end is the loop's next turn (a loop with a continue under it)
        bool label_used = false;
        bool cont_used = false;
    };
    struct GotoLabel {
        bool forward = false;               // `break 'label`: the label's block ends where the C label is
        bool used = false;
    };

    // statements
    void stmts(std::span<ir::Node* const> list, Lines& out, std::size_t depth);
    void list_range(const std::vector<ir::Node*>& list, std::size_t from, std::size_t to, Lines& out, std::size_t depth);
    void suite(const ir::Suite& s, Lines& out, std::size_t depth);
    void stmt(const ir::Node* s, Lines& out, std::size_t depth);
    virtual void local(const ir::Local& k, Lines& out, std::size_t depth);
    virtual void expr_stmt(const ir::Node* e, Lines& out, std::size_t depth);
    void if_stmt(const ir::If& k, Lines& out, std::size_t depth, const std::string& lead);
    void while_stmt(const ir::While& k, Lines& out, std::size_t depth);
    void do_while(const ir::DoWhile& k, Lines& out, std::size_t depth);
    void for_stmt(const ir::For& k, Lines& out, std::size_t depth);
    virtual void switch_stmt(const ir::Switch& k, Lines& out, std::size_t depth);
    virtual void return_stmt(const ir::Return& k, Lines& out, std::size_t depth);
    virtual std::string head() const { return "unsafe fn "; }
    virtual std::string type_text(const ir::TypeP& type) const { return p_.rtype(type); }
    virtual std::string unless(const ir::Node* test) { return "!" + wrap(cond(test), kUnary); }   // what ends a do loop
    virtual std::string selector(const ir::Switch& k) { return value(k.expr).text; }
    virtual std::string case_label(const ir::Node* label, const ir::Switch&) { return value(label).text; }
    virtual std::string simple(const ir::Node* e);             // an expression statement as Rust text ending in `;`
    bool has_goto_to(const ir::Node* node, const std::string& label) const;
    bool declares_used_after(const std::vector<ir::Node*>& list, std::size_t from, std::size_t to) const;

    // expressions
    virtual Code value(const ir::Node* e);                      // the C value
    Code natural(const ir::Node* e);
    virtual Code cond(const ir::Node* e);                       // the C value as a condition (Rust bool)
    Code binary(const ir::Binary& b, const ir::Node& n);
    Code unary(const ir::Unary& u, const ir::Node& n);
    Code cast(const ir::Cast& c, const ir::Node& n);
    Code call(const ir::Call& c, const ir::Node& n);
    Code library(Lib lib, const ir::Call& c, const ir::Node& n);
    Code literal(const ir::Lit& l, const ir::TypeP& type);
    Code aggregate(const ir::Node& n);
    Code array_value(const ir::NewArray& a, const ir::TypeP& type);
    std::string assign_text(const ir::Assign& a);       // `lv = v` (no semicolon)
    std::string incdec_text(const ir::Unary& u);
    Code place_address(const ir::Node* place);          // a raw pointer to a place
    Code convert(Code c, const ir::TypeP& to, const ir::Node* source = nullptr);
    std::optional<std::int64_t> fold(const ir::Node* e) const;
    std::string int_text(std::int64_t bits, const ir::TypeP& type) const;
    bool pure(const ir::Node* e) const;
    std::string local_name(const ir::Sym& sym) const;
    std::string wrap(const Code& c, int min_prec) const { return c.prec >= min_prec ? c.text : "(" + c.text + ")"; }
    static std::string block(const std::string& body) { return "{ " + body + " }"; }
    bool continues_here(const ir::Node* node) const;
    bool breaks_here(const ir::Node* node) const;

    Program& p_;
    const ir::MethodDecl* fn_;
    std::string fn_name_;
    std::map<std::string, std::string> statics_;
    std::vector<Target> targets_;
    std::map<std::string, GotoLabel> gotos_;
    std::size_t labels_ = 0;
};

}  // namespace cb::translate::backends::rust_c::detail
