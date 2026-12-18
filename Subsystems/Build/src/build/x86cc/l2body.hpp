// build/x86cc/l2body.hpp -- function bodies given to x86cc as calls rather than as C text (docs/design/compiler-tools.md, "Compiling from L2", seam 1).
//
// A compile of a C unit whose function bodies are empty (`int add(int a, int b) {}`, or `{` and the declarations of its locals,
// then `}`) can take a body from its caller: when the front end reaches a body the caller gives, it builds the function's
// statements from the calls of a BodyBuilder instead of reading them. Each call is the front end's own semantic action, the
// one its parser takes for the same C at the same point, so a body built here gives the same tree, and so the same object, as
// the text it stands for. The caller (build/l2cc: L2 lowered from translate::ir) knows nothing of OpenWatcom's types, and the
// front end nothing of L2's.
//
//     struct Add : x86cc::BodySource {
//         bool gives(std::string_view f) const override { return f == "add"; }   // others: the text's body is compiled
//         void build(std::string_view, x86cc::BodyBuilder& b) override {
//             b.expression_start();
//             auto sum = b.binary(x86cc::BinaryOp::Add, b.name("a"), b.name("b"));
//             b.return_value(sum, x86cc::Next::CloseBrace);
//         }
//     } bodies;
//     x86cc::Run r = x86cc::compile(x86cc::Target::i386, {"-bt=nt", "add.c"}, folder, {}, &bodies);
//
// The calls come in the order of the text: an expression's operands before its operator, except where the text has a word
// first (`(type)x`, `f(...)`, `if (...)`, `while (...)`, `x && y`: the call for the word, then the operands). A statement's call
// says what the text has after it (`Next`): that is what decides how the blocks the statement ends are closed, as the parser
// decides on the token it reads there. A builder's values are the front end's trees, good only inside the call that builds the
// body. A name that does not resolve, or a call the front end refuses, makes the builder fail (`failed()`, with why); what it
// built is still compiled, so the compile's object is not to be used then.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cb::build::x86cc {

// The binary operators, by their C meaning (each is the token the front end's semantic action takes).
enum class BinaryOp : std::uint8_t { Add, Sub, Mul, Div, Rem, Shl, Shr, And, Or, Xor, Eq, Ne, Lt, Le, Gt, Ge };

// The unary ones: `*x &x !x -x ~x +x ++x --x x++ x--`.
enum class UnaryOp : std::uint8_t { Deref, Address, Not, Neg, Complement, Plus, PreInc, PreDec, PostInc, PostDec };

// `=` and the compound assignments.
enum class AssignOp : std::uint8_t { Set, Add, Sub, Mul, Div, Rem, Shl, Shr, And, Or, Xor };

// The type of an integer constant, as C gives it to a literal (`1`, `1u`, `1L`, `1uL`, `1LL`, `1uLL`, and by its value).
enum class IntType : std::uint8_t { Int, UInt, Long, ULong, LongLong, ULongLong };

// A macro as the unit defines it: its replacement list, token by token (white space left out), each a token's text or one of the
// parameters. A function-like macro has `params` parameters (0 for `F()`); an object-like one has none (`params` -1). The builder's
// caller expands a macro the tree calls by these tokens, in their order, as the preprocessor puts them in front of the parser.
struct MacroToken {
    std::string text;   // the token's spelling (empty for a parameter)
    int param = -1;     // which parameter it stands for, or -1
};
struct Macro {
    int params = -1;
    std::vector<MacroToken> body;
};

// What the text has after a statement: another statement (or a label, `case`, `default`), `else`, the `}` of the block it is in,
// or the `while` that ends a `do`.
enum class Next : std::uint8_t { Statement, Else, CloseBrace, While };

class BodyBuilder {
public:
    struct Value {
        void* tree = nullptr;   // the front end's expression tree
    };
    struct Type {
        void* type = nullptr;     // the front end's type
        std::uint32_t mods = 0;   // the modifiers it leaves for a `*` made of it (a typedef's)
    };
    struct Logic {              // `x &&` or `x ||`, before the right operand
        void* tree = nullptr;
        bool and_ = true;
        bool skipped = false;
    };

    virtual ~BodyBuilder() = default;

    // -- expressions
    virtual void expression_start() = 0;   // a full expression begins (a statement's, a condition's, each part of a `for`)
    virtual Value name(std::string_view id, bool called = false) = 0;   // `called`: a `(` follows (an undeclared name is a function)
    // The macro of that name the unit defines, when it is one the caller can expand (no `#`, `##`, strings or variable arguments);
    // nothing otherwise. A name that is a macro is never a name(): the text's would have been expanded.
    virtual std::optional<Macro> macro(std::string_view id) = 0;
    virtual Value integer(std::uint64_t bits, IntType type) = 0;
    virtual Value binary(BinaryOp op, Value left, Value right) = 0;
    virtual Value unary(UnaryOp op, Value x) = 0;
    virtual Value assign(AssignOp op, Value target, Value value) = 0;
    virtual Type type(std::string_view text) = 0;   // a type as a cast writes it (`int4 *`), read from its text
    // ... or made from the tree: its base (`unsigned char`, `void`, a typedef name), then each `*` over it. Nothing for a base the
    // front end cannot take without reading it (a tag, a macro, a qualifier): its text is read then.
    virtual std::optional<Type> base_type(std::string_view words) = 0;
    virtual Type pointer_to(Type to) = 0;
    virtual Value cast(Type type, Value x) = 0;
    virtual Value member(Value object, std::string_view field, bool arrow) = 0;   // `object.field`, `object->field`
    virtual Value index(Value array, Value index) = 0;
    virtual Value comma(Value left, Value right) = 0;
    virtual Logic logical_left(bool and_, Value left) = 0;
    virtual Value logical(Logic left, Value right) = 0;
    // A call: call_start after what is called is made; then, with parameters, call_arg for each but the last and call_end with
    // the last. Without parameters call_start gives the call.
    virtual Value call_start(Value function, bool has_args) = 0;
    virtual void call_arg(Value arg) = 0;
    virtual Value call_end(Value last) = 0;

    // -- statements: each begins with statement() (before its label, its expression, its word, its `}`)
    virtual void statement() = 0;
    virtual void label(std::string_view name) = 0;        // `name:`
    virtual void expression(Value value, Next next) = 0;  // `value;`
    virtual void empty(Next next) = 0;                    // `;`
    virtual void return_value(Value value, Next next) = 0;
    virtual void return_void(Next next) = 0;
    virtual void break_(Next next) = 0;
    virtual void continue_(Next next) = 0;
    virtual void goto_(std::string_view label, Next next) = 0;
    virtual void open() = 0;                              // `{`
    virtual void close(Next next) = 0;                    // `}`
    virtual void if_(Value cond) = 0;                     // `if (cond)`: its statement follows; Next::Else after it takes the else
    virtual void while_() = 0;                            // `while`: then the condition is made
    virtual void while_cond(Value cond) = 0;              // `(cond)`: the statement follows
    virtual void do_() = 0;                               // `do`: its statement follows, ended with Next::While
    virtual void do_while(Value cond, Next next) = 0;     // `while (cond);`
    virtual void for_() = 0;                              // `for (`
    virtual void for_init(Value init) = 0;                // (none when the text has none)
    virtual void for_loop() = 0;                          // the first `;`
    virtual void for_cond(Value cond) = 0;                // (none when the text has none)
    virtual void for_step(Value step) = 0;                // (none when the text has none); the statement follows
    virtual void switch_(Value value) = 0;                // `switch (value)`: its `{` follows
    virtual void case_(std::int64_t value) = 0;           // `case value:`
    virtual void default_() = 0;                          // `default:`

    virtual bool failed() const = 0;
    virtual const std::string& why() const = 0;
};

// The bodies a compile takes from its caller. For each function the text defines, the front end asks `gives` by the function's
// name: if it does, the text's body holds no statements and `build` makes them; if not, the text's body is compiled.
class BodySource {
public:
    virtual ~BodySource() = default;
    virtual bool gives(std::string_view function) const = 0;
    virtual void build(std::string_view function, BodyBuilder& builder) = 0;
};

}  // namespace cb::build::x86cc
