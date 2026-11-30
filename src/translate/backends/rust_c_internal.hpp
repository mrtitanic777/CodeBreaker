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
#include "translate/backends/rust_c.hpp"
#include "translate/ir.hpp"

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

// ---- reading the tree (rust_c_program.cpp)
const ir::PtrType* as_ptr(const ir::TypeP& type);
const ir::ArrayType* as_array(const ir::TypeP& type);
const ir::PrimType* as_prim(const ir::TypeP& type);
bool is_ptr(const ir::TypeP& type);
bool is_array(const ir::TypeP& type);
bool is_integer(const ir::TypeP& type);
bool is_float(const ir::TypeP& type);
bool is_bool(const ir::TypeP& type);
bool is_signed(const ir::TypeP& type, bool char_signed);
unsigned bits_of(const ir::TypeP& type);
const ir::Node* strip_paren(const ir::Node* node);
bool has_mod(const std::vector<std::string>& mods, std::string_view mod);
bool is_null(const ir::Node* node);

enum class Lib { None, Printf, Puts, Putchar, Malloc, Calloc, Free, Strlen, Strcmp, Strcpy, Memset, Memcpy, Abs, Math1, Math2, Exit, Atoi };
Lib lib_of(std::string_view name);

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

    Lines function();
    Code global_value(const ir::Node* init, const ir::TypeP& type);

private:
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
    void local(const ir::Local& k, Lines& out, std::size_t depth);
    void expr_stmt(const ir::Node* e, Lines& out, std::size_t depth);
    void if_stmt(const ir::If& k, Lines& out, std::size_t depth, const std::string& lead);
    void while_stmt(const ir::While& k, Lines& out, std::size_t depth);
    void do_while(const ir::DoWhile& k, Lines& out, std::size_t depth);
    void for_stmt(const ir::For& k, Lines& out, std::size_t depth);
    void switch_stmt(const ir::Switch& k, Lines& out, std::size_t depth);
    void return_stmt(const ir::Return& k, Lines& out, std::size_t depth);
    std::string simple(const ir::Node* e);             // an expression statement as Rust text ending in `;`
    bool has_goto_to(const ir::Node* node, const std::string& label) const;
    bool declares_used_after(const std::vector<ir::Node*>& list, std::size_t from, std::size_t to) const;

    // expressions
    Code value(const ir::Node* e);                      // the C value
    Code natural(const ir::Node* e);
    Code cond(const ir::Node* e);                       // the C value as a condition (Rust bool)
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
