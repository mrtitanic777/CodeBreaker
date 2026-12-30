// What an expression of C++ means: which function of several is called, which conversions are made, where an object is
// put. The nodes it makes are those of build/front/tree.hpp; lowering.hpp makes C's of them.
//
// A class as a value is one of these: a Construct, a Call, a Conditional or Comma of them, or an lvalue that is copied
// byte for byte (LvalueToValue). It is an object only once it is in a place: a variable, an argument, a Temporary.
#pragma once

#include <functional>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "build/front/cplusplus/class_members.hpp"
#include "build/front/cplusplus/tree_walk.hpp"
#include "build/front/expressions.hpp"
#include "build/front/parser.hpp"

namespace cb::build::front::cplusplus {

class Semantics {
public:
    explicit Semantics(Unit& unit, Expressions& make) : unit_(unit), make_(make) {}

    using For = Expressions::For;

    // ---- conversions

    // How well a value fits a type, the best first.
    enum class Fit : std::uint8_t { Exact, Promotion, Standard, User, Open, None };
    struct Way {
        Fit fit = Fit::None;
        bool adds_qualifiers = false;
        bool makes_far = false;                 // a near object for a function that is for far ones
        bool to_void = false;                   // any pointer to void *
        bool as_temporary = false;              // a reference to an object of its own
        bool is_ambiguous = false;              // several functions could do it
        int steps = 0;                          // from a class to its base
        FunctionDeclaration* through = nullptr; // User: the constructor or conversion function,
        Fit after = Fit::Exact;                 // and how its result or argument fits,
        int after_steps = 0;
        bool is_possible() const { return fit != Fit::None; }
    };
    Way way(Expression* e, QualifiedType to, bool functions_too = true);
    // Less than 0: a is better.
    static int compare(const Way& a, const Way& b);

    // As the language converts by itself; it says what does not fit. For a reference the result is an lvalue.
    Expression* convert(Expression* e, QualifiedType to, For why);
    // (T)e, T(e), static_cast and the others.
    enum class CastWord : std::uint8_t { Written, Static, Reinterpret, Const, Dynamic };
    Expression* cast(QualifiedType to, Expression* e, Position at, CastWord how = CastWord::Written);
    // An operand of an operator of C: a class makes itself a number or a pointer, when it can in one way only. What
    // the operator takes (when a class has none of it, any will do): for if, while and ?: no pointer to what is const.
    enum class Takes : std::uint8_t { Any, Condition, Logical, Address, Number, Integer, Switched, Sum };
    Expression* built_in_operand(Expression* e, Takes what = Takes::Any);
    Expression* operand_beside(Expression* e, BinaryOperator op, const Expression* other, bool is_left);
    Expression* test(Expression* e, Takes what); // of !, &&, ||

    // An object, or a pointer to one, seen as its base's.
    Expression* to_base(Expression* e, const ClassDeclaration& base, bool checks_access = true);
    // A place for a value; an lvalue stays what it is.
    Expression* as_object(Expression* e);
    // What is assigned to, counted up or chosen, as the place it is.
    Expression* as_lvalue(Expression* e);

    // ---- calls

    // The best of some functions; it says why when there is none. `object`: what they are called for, or null.
    FunctionDeclaration* choose(std::span<Declaration* const> functions, Expression* object,
                                std::vector<Expression*>& arguments, Position at,
                                const std::vector<TemplateArgument*>* given = nullptr, bool says = true);
    // A call of just this function. `object`: an lvalue. `is_direct`: C::f, a virtual one is not looked for.
    Expression* call(FunctionDeclaration* function, Expression* object, std::vector<Expression*> arguments, Position at,
                     bool is_direct = false);
    Expression* call_pointer(Expression* function, std::vector<Expression*> arguments, Position at);
    Expression* call_member_pointer(MemberOfPointerExpression* function, std::vector<Expression*> arguments,
                                    Position at);
    // The arguments from the one numbered `from` on, as the function's declaration has them.
    std::vector<Expression*> with_defaults(const FunctionDeclaration& f, std::vector<Expression*> arguments,
                                           std::size_t from);
    // An object of the class made of the arguments.
    Expression* construct(QualifiedType type, std::vector<Expression*> arguments, Position at, bool says = true);
    // `p->C::C(...)`: the constructor called for an object that is there, which is the result.
    Expression* construct_again(Expression* object, std::vector<Expression*> arguments, Position at);
    // operator op, among the members of the first operand's class and outside; null: it is C's.
    Expression* operation(Operator op, std::vector<Expression*> operands, Position at);

    Expression* this_object(Position at); // *this; null outside a member function
    Expression* member(Expression* object, Declaration* member, const ClassDeclaration* found_in, Position at,
                       bool is_qualified);

    // ---- access
    bool may_use(const Declaration& member, const ClassDeclaration* found_in, const ClassDeclaration* object_of) const;
    void check_access(const Declaration& member, const ClassDeclaration* found_in, const ClassDeclaration* object_of,
                      Position at);

    // ---- what is around
    void set_parser(Parser* p) { parser_ = p; }
    const ClassDeclaration* inside() const; // the class whose member is read
    const FunctionDeclaration* function() const;
    // One that is made without the parser; null: the parser's again. The one before it is given back.
    const FunctionDeclaration* set_function(const FunctionDeclaration* f) { return std::exchange(function_, f); }

    // `A::x;` in a class gives a member of a base another access.
    void give_access(const ClassDeclaration& c, const Declaration* member, Access access) {
        regiven_[member].push_back({&c, access});
    }
    // C::f of several functions: a virtual one is called directly.
    bool is_direct(const OverloadedExpression* e) const { return direct_.contains(e); }

    // Set by the templates' part.
    std::function<FunctionDeclaration*(TemplateDeclaration&, const std::vector<Expression*>&,
                                       const std::vector<TemplateArgument*>*)>
        make_from_template;
    std::function<void(const ClassDeclaration&)> complete; // a class of a template is made when it is needed
    // Functions outside of classes: those of the operands' namespaces and the ones in sight.
    std::function<std::vector<Declaration*>(Name)> functions_in_sight;

    Unit& unit() { return unit_; }
    Expressions& make() { return make_; }
    bool is_null(const Expression* e) const;
    // `mutable` members, and the variables of unions without a name, by their members.
    void set_mutable(const Declaration* field) { mutables_.insert(field); }
    void set_variable_of(const FieldDeclaration* field, VariableDeclaration* whole) { wholes_[field] = whole; }
    VariableDeclaration* variable_of(const FieldDeclaration* field) const {
        const auto known = wholes_.find(field);
        return known != wholes_.end() ? known->second : nullptr;
    }
    bool same_member(QualifiedType a, QualifiedType b) const; // with the const and volatile of a function
    // Whether `this` of a function can lead to such an object: a near one has no segment.
    bool reaches(const FunctionDeclaration& f, QualifiedType object) const;
    // Whether what lies on the stack is far though the model's data are near (/Aw, /Au).
    static bool stack_is_far(const Target& target) {
        return target.is_16() && target.stack_is_elsewhere && !target.far_data();
    }
    static Distance written_distance(const Qualifiers& q);     // also by what it is based on
    static QualifiedType innermost_object(QualifiedType type); // of an array the element, with how far it is alone
    bool makes_far(const FunctionDeclaration& f, QualifiedType object) const; // of a near object
    bool same(QualifiedType a, QualifiedType b, bool with_qualifiers = false) const {
        return make_.same(a, b, with_qualifiers);
    }

private:
    Way way_to_value(Expression* e, const Type* to, bool functions_too);
    Way way_to_reference(Expression* e, QualifiedType to, bool functions_too);
    bool is_still_place(const Expression* e) const;
    Way way_of_pointers(QualifiedType from, QualifiedType to) const;
    Way way_through_functions(Expression* e, QualifiedType to);
    Way way_of_object(Expression* object, const FunctionDeclaration& f);
    // Where a function's `this` leads, and where an object is: Near or not. Far and huge are the same to a function.
    bool is_near_this(const FunctionDeclaration& f) const;
    bool is_near_object(QualifiedType type) const;
    static Distance distance_of_object(QualifiedType type); // as it is written, or as its class is
    Distance distance_of_place(const Expression* e) const;  // never Default
    bool makes_temporary(const Expression* e, const Way& w) const;
    Expression* on_the_stack(Expression* made); // refuses an object whose constructor cannot reach it there
    // The type of a parameter as such an argument takes it: what only copies bytes reads them from far memory too.
    QualifiedType parameter_for(const FunctionDeclaration& f, std::size_t i, const Expression* argument) const;
    struct Candidate {
        FunctionDeclaration* function = nullptr;
        std::vector<Way> ways; // the object's, then the arguments'
        bool from_template = false;
    };
    // Negative: a is better, positive: b is; 0: neither.
    static int compare(const Candidate& a, const Candidate& b);
    int compare_with_built_in(const Candidate& chosen, Operator op, std::span<Expression* const> operands);
    // What a class makes itself with a function of its own, or of its bases.
    std::vector<FunctionDeclaration*> functions_to_scalars(const Expression* e) const;
    std::vector<FunctionDeclaration*> conversions_of(QualifiedType object) const;
    bool may_convert(QualifiedType object, const FunctionDeclaration& f) const;
    int changes_of_object(QualifiedType object, const FunctionDeclaration& f) const; // for `this`: the fewer the better
    FunctionDeclaration* best_conversion(QualifiedType object, std::span<FunctionDeclaration* const> all, bool may_differ);
    Way way_by_conversions(Expression* e, QualifiedType to, bool is_beside = false);  // (or beside something of the type)
    Expression* converted_by(FunctionDeclaration* f, Expression* e);
    Expression* field(Expression* object, FieldDeclaration* field, const ClassDeclaration* found_in, Position at);
    Expression* imagined(QualifiedType type, Position at); // something of a type, for `way` only
    Expression* converted(Expression* e, QualifiedType to, const Way& way, bool checks_access = true);
    void warn_of_other_records(QualifiedType from, QualifiedType to, Position at);
    Expression* made_through(Expression* e, QualifiedType to, const Way& way);
    Expression* called(CallExpression* call, QualifiedType result);
    Expression* wrong(Position at, int number, std::string text);
    bool is_friend(const ClassDeclaration& of) const;

    Unit& unit_;
    Expressions& make_;
    Parser* parser_ = nullptr;
    const FunctionDeclaration* function_ = nullptr;
    std::unordered_set<const Declaration*> mutables_;
    std::unordered_map<const FieldDeclaration*, VariableDeclaration*> wholes_;
    struct Given {
        const ClassDeclaration* in;
        Access access;
    };
    std::unordered_map<const Declaration*, std::vector<Given>> regiven_;
    std::unordered_set<const Expression*> direct_;
};

// Whether an lvalue can be written twice in a tree: nothing happens when its address is worked out.
bool is_quiet(const Expression* e);

} // namespace cb::build::front::cplusplus
