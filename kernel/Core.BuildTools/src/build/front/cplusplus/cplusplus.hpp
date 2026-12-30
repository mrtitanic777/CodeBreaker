// What only C++ has, read where the parser of C asks for it (CppParts in build/front/parser.hpp).
//
//     Parser(unit, tokens, make_cpp_parts(unit, "shapes.cpp").get()).parse_unit();
//
// lookup.cpp has the names, classes.cpp the classes and functions, cpp_expressions.cpp and cpp_statements.cpp the rest.
#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "build/front/cplusplus/semantics.hpp"
#include "build/front/parser.hpp"

namespace cb::build::front::cplusplus {

// `source`: the file's name; it is in the names of what is in a namespace without a name.
// `makes_c`: at the end of the unit its trees are made those of C (lowering.hpp), as the generators take them.
std::unique_ptr<CppParts> make_cpp_parts(Unit& unit, std::string source = {}, bool makes_c = true);

class Cplusplus final : public CppParts {
public:
    Cplusplus(Unit& unit, std::string source, bool makes_c)
        : unit_(unit), source_(std::move(source)), makes_c_(makes_c) {}

    bool external_declaration(Parser& p) override;
    VariableDeclaration* nameless_union(Parser& p, const Specifiers& specifiers) override;
    QualifiedType record(Parser& p, ClassKey key, Position at, Specifiers& specifiers) override;
    QualifiedType named_type(Parser& p) override;
    bool starts_type(const Parser& p, std::size_t ahead) const override;
    const Type* member_pointer_of(Parser& p) override;
    bool declarator_name(Parser& p, Declarator& d) override;
    void function_suffix(Parser& p, FunctionType& type) override;
    Declaration* find(const Parser& p, Name name) override;
    Declaration* find_tag(const Parser& p, Name name) override;
    Scope* scope_of_tag(Parser& p) override;
    FunctionDeclaration* declare_function(Parser& p, const Specifiers& s, const Declarator& d) override;
    VariableDeclaration* declare_variable(Parser& p, const Specifiers& s, const Declarator& d) override;
    void before_body(Parser& p, FunctionDeclaration* f) override;
    bool initialize(Parser& p, VariableDeclaration* v) override;
    Initializer* element(Parser& p, QualifiedType type) override;
    Initializer* left_out(Parser& p, QualifiedType type) override;

    bool is_declaration(Parser& p) override;
    Statement* statement(Parser& p) override;

    Expression* primary(Parser& p) override;
    Expression* member(Parser& p, Expression* object, bool through_pointer) override;
    Expression* member_of_pointer(Parser& p, Expression* object, Expression* pointer, bool through_pointer,
                                  Position at) override;
    Expression* call(Parser& p, Expression* function, std::vector<Expression*>& arguments, Position at) override;
    Expression* index(Parser& p, Expression* object, Expression* index, Position at) override;
    Expression* unary(Parser& p, UnaryOperator op, Expression* operand, Position at) override;
    Expression* binary(Parser& p, BinaryOperator op, Expression* left, Expression* right, Position at) override;
    Expression* assign(Parser& p, std::optional<BinaryOperator> op, Expression* to, Expression* value,
                       Position at) override;
    Expression* conditional(Parser& p, Expression* test, Expression* then, Expression* otherwise, Position at) override;
    Expression* cast(Parser& p, QualifiedType to, Expression* e, Position at) override;
    Expression* convert(Parser& p, Expression* e, QualifiedType to, Expressions::For why) override;
    Expression* test(Parser& p, Expression* e) override;
    Expression* switched(Parser& p, Expression* e) override;
    Expression* full(Parser& p, Expression* e) override;
    void end_of_unit(Parser& p) override;
    std::vector<const FunctionDeclaration*> unused_members() const override;

private:
    // A::B:: before a name.
    struct Qualifier {
        bool is_there = false;
        bool is_wrong = false; // (and it was said)
        Scope* scope = nullptr;
        ClassDeclaration* of = nullptr; // the class whose scope it is
        const Type* hangs_on = nullptr; // or a template's parameter: T::
    };
    struct Found {
        Declaration* declaration = nullptr;
        const ClassDeclaration* in = nullptr;
        bool is_ambiguous = false;
    };
    Semantics& means(Parser& p);
    void check_handlers(const TryCatchStatement& s, const Semantics& means);
    void check_jumps();                             // past the first values of variables, in every function
    Found find_here(Scope* scope, Name name) const; // in this scope, a class with its bases
    Found look_up(const Parser& p, Name name) const;
    // Calls visit for each scope whose names are in sight, the innermost first, until it says true.
    void each_in_sight(const Parser& p, const std::function<bool(Scope*)>& visit) const;
    Declaration* find_tag_here(Scope* scope, Name name) const; // the same for struct X, whatever else is named X
    Found look_in(const Qualifier& q, Name name) const;
    Qualifier read_qualifier(Parser& p);
    // The place behind A in A(...), and behind A<int> in A<int>(...), where `c` is that class; else 0.
    static std::size_t behind_own_name(const Parser& p, std::size_t ahead, const ClassDeclaration* c);
    bool leads_on(const Parser& p, std::size_t ahead) const; // a name with :: behind it, or List<...>::
    QualifiedType type_of(Declaration* d);
    Scope* around(const Parser& p) const;                       // the innermost namespace, or the file
    static const ClassDeclaration* class_read(const Parser& p); // whose members are read just here

    bool makes_object(const Parser& p,
                      std::size_t ahead) const override; // the ( behind a type there: T(5), not T (*)(int)
    void read_operator(Parser& p, Declarator& d);
    void read_bases(Parser& p, ClassDeclaration& c);
    void take_distance_of_bases(ClassDeclaration& c);
    void read_class(Parser& p, ClassDeclaration& c);
    void read_member(Parser& p, ClassDeclaration& c, Access access);
    void read_friend(Parser& p, ClassDeclaration& c);
    void add_field(Parser& p, ClassDeclaration& c, FieldDeclaration* f, const Specifiers& s, Access access);
    void finish_class(Parser& p, ClassDeclaration& c);
    TokenRange skip_body(Parser& p);
    void read_waiting_bodies(Parser& p);
    void read_body(Parser& p, FunctionDeclaration* f, TokenRange tokens);
    void add_class_name(Scope& scope, ClassDeclaration* c);

    bool read_linkage(Parser& p);
    void read_namespace(Parser& p);
    void read_declaration(Parser& p); // one in a scope that ends behind it or later
    void read_using(Parser& p);
    void read_template(Parser& p);
    std::vector<TemplateArgument*> read_template_arguments(Parser& p); // behind the <, with the >
    std::vector<TemplateParameterDeclaration*> read_template_parameters(Parser& p, Scope* scope);
    Scope* bound(const std::vector<TemplateParameterDeclaration*>& parameters,
                 const std::vector<TemplateArgument*>& arguments, Scope* outer);
    struct Outside { // a member of a class template, defined outside it
        std::vector<TemplateParameterDeclaration*> parameters;
        TokenRange tokens;
        Scope* scope;
    };
    void read_outside(Parser& p, ClassDeclaration& c, const Outside& o);
    void read_made_head(Parser& p, TemplateDeclaration& t, FunctionDeclaration& f, TokenRange tokens);
    void read_made_body(Parser& p, TemplateDeclaration& t, const TemplateDeclaration::Made& made);
    bool is_made(const ClassDeclaration& c) const; // of a template, or in such a class
    bool is_whole(Parser& p, QualifiedType type);  // no class that is only named; a template's is made
    void check_member_pointers(Position at);
    void check_member_pointers(const ClassDeclaration& c, Position at);
    bool has_known_form(QualifiedType type, Position at); // a pointer to a member of a class nobody knows has none
    ClassDeclaration* make_class(Parser& p, TemplateDeclaration& t, std::vector<TemplateArgument*> arguments,
                                 Position at);
    FunctionDeclaration* make_function(Parser& p, TemplateDeclaration& t, const std::vector<Expression*>& arguments,
                                       const std::vector<TemplateArgument*>* given);
    void complete(Parser& p, const ClassDeclaration& c); // of a template: made now

    // Of numbers and pointers, objects among them made such.
    Expression* binary_of_c(Parser& p, BinaryOperator op, Expression* left, Expression* right, Position at);
    Expression* read_name(Parser& p);
    Expression* read_new(Parser& p, bool is_global);
    Expression* read_delete(Parser& p, bool is_global);
    Expression* read_named_cast(Parser& p);
    Expression* read_made(Parser& p); // T(x)
    Expression* read_made_of(Parser& p, QualifiedType type, Position at); // (x), behind the type
    Expression* named(Parser& p, const Found& found, Position at, bool is_qualified);
    Expression* without_object(Parser& p, const Found& found, std::uint32_t start, Position at, bool is_qualified);
    Expression* default_made(Parser& p, QualifiedType type, Position at); // null: nothing is done
    Expression* made_of(Parser& p, QualifiedType type, std::vector<Expression*> arguments, bool is_given, Position at);
    Initializer* first_value(Parser& p, Expression* e);
    void lies_on_the_stack(ValueDeclaration& v) const;
    bool read_first_value(Parser& p, VariableDeclaration* v); // false: the parser of C reads it
    void set_first_value(Parser& p, VariableDeclaration* v, Expression* e);
    void reaches_parts(Parser& p, const FunctionDeclaration& destructor);
    void uses_destructor(Parser& p, QualifiedType type, Position at);
    Expression* wrong(Parser& p, Position at, int number, const std::string& text);

    void declare_new_and_delete(Parser& p);
    void read_used_bodies(Parser& p);
    void make_implicit_body(Parser& p, FunctionDeclaration& f);
    bool bring(Parser& p, FunctionDeclaration& f); // a body that was not needed so far; false: there is none

    Unit& unit_;
    std::string source_;
    bool makes_c_;
    std::unique_ptr<Semantics> semantics_;
    Linkage linkage_ = Linkage::Cpp;
    bool only_declares_ = false; // extern "C" without braces

    // Behind `A::` in a declarator names are looked up in A first.
    Scope* declared_in_ = nullptr;   // A's
    Scope* declared_from_ = nullptr; // where that is written
    // The scope of A for the first value of A::x, while the parser of C reads it.
    std::optional<Parser::InScope> in_first_value_;
    int unions_ = 0; // without a name, that are variables
    int classes_ = 0; // begun and not ended
    int makings_ = 0; // of templates, one in the other
    struct Waiting {
        FunctionDeclaration* function;
        TokenRange tokens;
        Scope* scope;
        bool is_outside = false;                   // of a class's template, but written outside it
    };
    std::vector<Waiting> waiting_;                 // bodies in classes, read when the outermost class has ended
    std::vector<FunctionDeclaration*> in_classes_; // those that were read
    std::vector<Waiting> when_used_;               // of templates
    std::unordered_map<const ClassDeclaration*, bool> made_; // of a template, by its tokens
    std::unordered_set<const ClassDeclaration*> elsewhere_;  // extern template class List<int>; another file has its members
    std::vector<ClassDeclaration*> all_here_;      // template class List<int>;
    std::unordered_map<const TemplateDeclaration*, std::vector<Outside>> outside_;
    std::unordered_map<const TemplateDeclaration*, TokenRange> declared_only_; // functions without a body yet
    bool in_static_list_ = false;                     // what is read are the first values in { } of a static variable
    std::unordered_set<const Declaration*> seen_;     // variables whose linkage is settled
    std::unordered_set<const Expression*> by_this_;   // members of *this that say no object
    std::unordered_set<const Expression*> qualified_; // ... and name their class: A::m
    TemplateDeclaration* reading_template_ = nullptr;
};

} // namespace cb::build::front::cplusplus
