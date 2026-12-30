// The functions and variables of C++ made plain C, in place: afterwards the generators' hand-over
// (build/front/lower.hpp) finds only what C has.
//
//     Lowering lowering(unit, semantics, names, bring);
//     lowering.unit_ended({});        // everything in unit.defined, and all that these need
//
// References are pointers, `this` and the place for a result that is an object are parameters, objects are made and
// destroyed by calls, and what the compiler makes of its own (tables, deleting destructors, the start-up code) is
// declared like anything else.
//
// lowering.cpp has the functions and their statements, lowering_expressions.cpp the expressions, lowering_objects.cpp
// objects, classes and their bases, compiler_made.cpp the functions and tables nobody writes, exception_tables.cpp
// what the library reads for exceptions and run-time type information.
#pragma once

#include <functional>
#include <map>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "build/front/cplusplus/c_nodes.hpp"
#include "build/front/cplusplus/class_layout.hpp"
#include "build/front/cplusplus/linker_names.hpp"
#include "build/front/cplusplus/member_pointers.hpp"
#include "build/front/cplusplus/semantics.hpp"

namespace cb::build::front::cplusplus {

// An object made for the function that is called, which destroys it.
bool is_object_argument(const Expression* e);
// Whether such an object is there already while something else is worked out that may throw.
bool are_arguments_guarded(const std::vector<Expression*>& arguments, const Expression* function);

class Lowering {
public:
    // `bring`: reads or makes the body of a function that is used, when it was only kept so far; false: another
    // module has it.
    Lowering(Unit& unit, Semantics& means, std::string source, std::function<bool(FunctionDeclaration&)> bring)
        : unit_(unit), means_(means), c_(unit, means.make()), names_(unit, std::move(source)),
          bring_(std::move(bring)) {
        c_.function_type = [this](const FunctionDeclaration& f) -> const Type* {
            const auto known = types_.find(&f);
            return known != types_.end() ? known->second : f.type.type;
        };
    }

    void unit_ended(std::span<ClassDeclaration* const> made_whole);

private:
    using Statements = std::vector<Statement*>;

    // ---- how functions are called
    struct Header {
        const FunctionType* type = nullptr; // C's
        Convention convention = Convention::Default;
        bool for_object = false;          // it has `this`,
        bool self_last = false;           // behind the other arguments;
        bool hidden = false;              // the place for its result,
        bool hidden_before_self = false;  // which then is the last argument but `this`;
        const Type* place = nullptr;      // the pointer to it that is handed over;
        bool makes_virtual_bases = false; // and a number that says whether to make the virtual bases
        const ClassDeclaration* of = nullptr;
    };
    Header header_of(const FunctionType& type, const ClassDeclaration* of, SpecialMember special);
    Header header_of(const FunctionDeclaration& f);
    std::vector<Expression*> arranged(const Header& h, Expression* self, Expression* hidden,
                                      std::vector<Expression*> arguments);
    bool is_by_hidden_pointer(QualifiedType result, bool is_member) const;
    // The declaration as others may name it: with its name for the linker, and brought here when nobody else has it.
    void unwound(QualifiedType type); // an object of the type is destroyed when something is thrown
    void keep_what_makes(const CallExpression& e, bool is_argument); // the object that is the result of a call
    void know(FunctionDeclaration& f);                               // it gets its name, and its body is asked for
    void need(FunctionDeclaration& f);                               // the same for one that is called
    // An inline or implicit function of a class that is imported: the other module has it, and its body is here only to
    // go into the place of calls.
    bool is_elsewhere(const FunctionDeclaration& f) const {
        return f.attributes.is_import && (f.is_inline || f.is_implicit) && !unit_.target.is_16();
    }
    void export_classes(const Scope& scope); // all there are in it
    void export_class(ClassDeclaration& c);
    VariableDeclaration* imported_table(const std::string& name, const Type* element, std::size_t count);
    void need(VariableDeclaration& v);

    // ---- functions
    void function(FunctionDeclaration& f);
    void add_prologue(FunctionDeclaration& f, Statements& out);
    void variable(VariableDeclaration& v);
    void call_before_main(FunctionDeclaration& f);
    std::vector<FunctionDeclaration*> beginnings_; // 16 bits: what makes the file's objects, in their order
    bool in_initializers_segment_ = false;         // #pragma init_seg holds for the variable that is made
    // What a variable that lives as long as the program begins with, and what is done at its end.
    void dynamic_value(VariableDeclaration& v, Statements& made, Statements& gone);
    void split_constants(const Again& place, QualifiedType type, Initializer& i, Statements& made);
    Statement* at_exit(Statements gone);
    bool has_constructed(const Initializer& i) const;
    bool is_constant(const Initializer& i) const;
    void lower_constants(Initializer& i, QualifiedType type);
    void store_lowered(const Again& place, QualifiedType type, Initializer*& i,
                       Statements& out); // ... put in their place
    Again place_of_element(const Again& place, QualifiedType type, const Initializer::Element& e);
    bool holds_member_pointer(QualifiedType type) const;

    // What is destroyed when a block is left.
    struct Object {
        Again place;
        QualifiedType type;
        const CompoundStatement* block = nullptr;
        bool only_unwound = false; // a constructor's: destroyed only when an exception leaves it
        bool as_base = false;
        int state = -1;  // while it lives,
        int before = -1; // and behind it
    };
    void add_object(Object o, Statements& out);
    void destroy_down_to(std::size_t depth, Statements& out); // (they stay known: another way may lead on)
    void leave_block(std::size_t depth, Statements& out);

    // ---- statements
    void statement(Statement* s, Statements& out);
    // What `make` adds, with a flag for each temporary that says whether it is there when something is thrown.
    // `goes_on`: control comes out behind it.
    template <class Make> void guarded(Statements& out, bool goes_on, const Make& make);
    Statement* inner(Statement* s);
    void compound(CompoundStatement* s, Statements& out);
    void local(VariableDeclaration& v, Statements& out);
    void static_local(VariableDeclaration& v, Statements& out);
    void first_value(const Again& place, QualifiedType type, Initializer*& i, Statements& out);
    void return_statement(ReturnStatement* s, Statements& out);
    void return_result(Statements& out);
    TemporaryExpression* kept_temporary(const VariableDeclaration& v) const;
    void keep_temporary(VariableDeclaration& v, Statements& out);
    struct Loop {
        std::size_t depth = 0;
        int region = 0;
        bool is_switch = false;
        LabelDeclaration* break_label = nullptr;
        LabelDeclaration* continue_label = nullptr;
    };
    void loop_body(Statement*& body, Loop loop, Statements& behind);
    LabelDeclaration* new_label(const char* name);
    Statement* label(LabelDeclaration* l);
    Statement* go_to(LabelDeclaration* l);
    void find_labels(Statement* s, std::vector<const CompoundStatement*>& around);
    // From here to the place outside, by way of the handlers that are left.
    void leave_for(LabelDeclaration* target, std::size_t depth, int region, Statements& out);

    // ---- exceptions
    void try_statement(TryCatchStatement* s, Statements& out);
    int new_state(int to, Statement* action);
    void enter(int state, Statements& out);

    void tell_return_places(VariableDeclaration* table);
    void finish_frame(FunctionDeclaration& f);
    void structured_try(Position at);
    Expression* thrown(ThrowExpression* e);
    QualifiedType without_qualifiers(const PointerType& pointer);
    VariableDeclaration* type_descriptor(QualifiedType type);
    VariableDeclaration* throw_information(QualifiedType type);
    VariableDeclaration* object_locator(const ClassDeclaration& c, const VirtualTable& table);
    // Where an object has its first pointer to virtual functions, by which the library finds out what it is; it can lie
    // in a virtual base.
    struct TablePlace {
        Expression* before = nullptr;   // worked out first
        Expression* pointer = nullptr;  // null when the object's is
        Expression* distance = nullptr; // from the object
    };
    TablePlace table_place(Expression* object, const ClassDeclaration& c);
    Expression* type_id(TypeIdExpression* e);
    Expression* dynamic_cast_of(CastExpression* e);

    // ---- expressions
    // What it is worth. An object or a record: its place, seen as a value.
    Expression* value(Expression* e);
    Expression* effect(Expression* e); // only what it does; null: nothing
    Expression* place(Expression* e);
    Expression* test(Expression* e);
    // An object made of the value in a place that holds none yet.
    Expression* put(const Again& where, QualifiedType type, Expression* e);
    // The whole of an expression, its temporaries destroyed at its end.
    enum class As : std::uint8_t { Value, Effect, Place, Test };
    static bool makes_objects(const Expression* e);
    Expression* whole(Expression* e, As as);
    Expression* whole_put(const Again& where, QualifiedType type, Expression* e);
    Expression* put_base(const Again& where, const Type* type, Expression* e);
    template <class Make> Expression* with_temporaries(Expression* e, const Make& make);

    Expression* called(CallExpression* e, const Again* where);
    Expression* argument(Expression* e);
    ArgumentObjectExpression* argument_object(Expression* e);
    std::vector<Expression*> guarded_arguments(const std::vector<Expression*>& given, Expression*& handed_over);
    void add_behind(std::vector<Expression*>& arguments, const Header& h, Expression* last);
    Expression* temporary_place(TemporaryExpression* e);
    Expression* as_temporary(Expression* e); // a value that is an object, in one
    Expression* assigned(AssignExpression* e, bool is_used);
    Expression* library_call(const char* name, std::vector<Expression*> arguments, const Type* result,
                             Distance distance = Distance::Default);
    Expression* made_new(NewExpression* e);
    Expression* deleted(DeleteExpression* e);
    // The function in the table of an object, which destroys it and does what `how` says: see deleting_destructor.
    Expression* destroyed_by_table(const FunctionDeclaration& destructor, const Again& object, std::int64_t how);
    std::vector<Expression*> deleting_arguments(const FunctionType& type, Expression* object, std::int64_t how);

    // ---- pointers to members
    Expression* member_pointer(PointerToMemberExpression* e);
    std::vector<Expression*> member_pointer_words(const PointerToMemberExpression& e);
    std::vector<Expression*> null_words(const MemberPointerType& type);
    Expression* of_words(std::vector<Expression*> words, QualifiedType type);
    Expression* member_pointer_cast(CastExpression* e);
    Expression* same_member_pointers(BinaryExpression* e);
    Expression* is_no_null(Expression* e);
    std::vector<Again> words_of_value(Expression* e, const MemberPointerType& type, Expression*& first);
    // Where the member is in the object at `self`.
    Expression* place_of_member(const Again& self, const MemberPointerType& type, const std::vector<Again>& words);
    static bool is_function_pointer(const MemberPointerType& type);

    // ---- objects
    Expression* construct(const Again& where, QualifiedType type, ConstructExpression* e, bool as_base = false);
    Expression* destroy(const Again& where, QualifiedType type, bool as_base = false); // null: nothing to do
    Expression* copied(const Again& to, QualifiedType type, Expression* from);
    bool has_destructor(QualifiedType type) const;
    // From an object to a base of it. `is_whole`: the object is known to be just of its class.
    Expression* at_place(const Again& self, const ClassDeclaration& c, const Place& p, bool is_whole = false);
    Expression* to_base(Expression* pointer, const std::vector<const ClassDeclaration*>& path, bool may_be_null);
    Expression* from_base(Expression* pointer, const std::vector<const ClassDeclaration*>& path, bool may_be_null,
                          const Type* to);
    Expression* virtual_base_distance(const Again& self, const ClassDeclaration& c, const ClassDeclaration& base);
    void set_tables(const Again& self, const ClassDeclaration& c, Statements& out);
    Place of_whole(const ClassDeclaration& c, std::uint32_t offset) const;

    // ---- what the compiler makes
    enum class Iterator : std::uint8_t { Construct, Destroy, SafeConstruct, SafeDestroy };
    FunctionDeclaration* iterator(Iterator which, Distance objects);
    Expression* all_elements(Iterator which, Expression* first, QualifiedType element, Expression* count,
                             FunctionDeclaration* f, FunctionDeclaration* destructor);
    FunctionDeclaration* deleting_destructor(const ClassDeclaration& c, bool of_vectors);
    // Where `this` of a member function, or of one made for a class, leads; and its type.
    Distance self_distance(const FunctionDeclaration& f) const;
    const Type* self_type(const FunctionDeclaration& f);
    Distance memory_distance(QualifiedType type) const;
    Expression* made_new_huge(NewExpression* e);
    Expression* deleted_huge(DeleteExpression* e);
    FunctionDeclaration& for_memory_of(QualifiedType type, FunctionDeclaration& f); // operator new or delete
    FunctionDeclaration* virtual_deleting_destructor(const ClassDeclaration& c);    // for the tables of a class
    FunctionDeclaration* whole_destructor(const ClassDeclaration& c);               // the virtual bases as well
    FunctionDeclaration* destructor_of_whole(const ClassDeclaration& c);
    FunctionDeclaration* closure(FunctionDeclaration& constructor, bool of_copies);
    FunctionDeclaration* thunk(const VirtualEntry& entry, FunctionDeclaration& to);
    CompoundStatement* jump_with_arguments(const VirtualEntry& entry, FunctionDeclaration& to,
                                           const FunctionType& type);
    Expression* virtual_call(const FunctionDeclaration& f, const Type* as);
    FunctionDeclaration* library_function(const char* name, const Type* result, std::vector<QualifiedType> parameters,
                                          Convention convention, Distance distance = Distance::Default);
    FunctionDeclaration* own_function(const std::string& name, const FunctionType& type, bool is_common);
    FunctionDeclaration* outside_function(const std::string& name, const FunctionType& type); // one another object has
    VariableDeclaration* virtual_table(const ClassDeclaration& c, const VirtualTable& t);
    void place_table(VariableDeclaration& table, Distance distance) const;
    const Type* pointer_to_table(const Type* entry, Distance distance);
    VariableDeclaration* virtual_base_table(const ClassDeclaration& c, const VirtualBaseTable& t);
    VariableDeclaration* table(const std::string& name, const Type* element, const std::vector<Expression*>& values);
    VariableDeclaration* own_data(const std::string& name, QualifiedType type);
    Initializer* first(Expression* e);
    Expression* address_in(FunctionDeclaration& f, const Type* as); // for tables
    std::string next_own_name();                                    // $E1, $E2 ...

    Unit& unit_;
    Semantics& means_;
    CNodes c_;
    LinkerNames names_;
    std::function<bool(FunctionDeclaration&)> bring_;

    // ---- the function that is made now
    struct Guard { // of a temporary, or of the memory `new` got
        VariableDeclaration* flag = nullptr;
        Expression* cleanup = nullptr;
    };
    struct Now {
        FunctionDeclaration* function = nullptr;
        Header header;
        ParameterDeclaration* self = nullptr;
        ParameterDeclaration* hidden = nullptr;
        ParameterDeclaration* makes_virtual_bases = nullptr;
        std::vector<Object> objects;
        std::vector<const CompoundStatement*> blocks;
        std::vector<Loop> loops;
        std::unordered_map<const LabelDeclaration*, std::vector<const CompoundStatement*>> labels;
        std::unordered_map<const LabelDeclaration*, std::size_t> label_depths; // of those passed already
        // exceptions
        bool has_frame = false;
        bool has_structured = false; // a __try, which no function with a frame can have
        bool is_mixed = false;       // a try behind a __try: said already
        int state = -1;
        struct State {
            int to = -1;
            int cleanup = -1;
        };
        std::vector<State> states;
        std::vector<ExpressionStatement*> state_changes;
        struct ReturnPlace { // a call of setjmp, and the state it is in
            CallExpression* call = nullptr;
            int state = -1;
        };
        std::vector<ReturnPlace> return_places;
        CppFrame* frame = nullptr;
        struct Try {
            int low = 0, high = 0, handlers_high = 0;
            std::vector<CatchClause> clauses;
            std::vector<int> handlers;
        };
        std::vector<Try> tries;
        struct Region { // the function itself or a handler: what is appended to it
            int outer = -1;
            std::size_t objects = 0;
            int state = -1;
            const CompoundStatement* block = nullptr;
            Statements behind;
        };
        std::vector<Region> regions;
        int region = 0;
        std::vector<Guard> guards;
        bool guards_state = false;
        VariableDeclaration* result = nullptr; // what a handler gives back
        VariableDeclaration* guard_bits = nullptr;
        int guarded = 0;
    };
    Now now_;
    // Temporaries of the full expression that is made now.
    struct Made {
        Again place;
        QualifiedType type;
        VariableDeclaration* flag;
    };
    struct Full {
        std::vector<Made> made;
        Expression* before = nullptr; // the flags set to 0
    };
    Full* full_ = nullptr;
    int conditional_ = 0;
    std::unordered_map<const VariableDeclaration*, VariableDeclaration*> kept_;

    // ---- the unit
    std::vector<ValueDeclaration*> made_; // what comes out, in its order
    std::vector<FunctionDeclaration*> wanted_;
    std::unordered_set<const Declaration*> known_;
    std::unordered_set<const Declaration*> done_;
    std::unordered_map<const FunctionDeclaration*, const FunctionType*> types_; // to be set when all is made
    std::unordered_map<FunctionDeclaration*, std::vector<ParameterDeclaration*>> parameters_; // the same
    std::map<std::string, FunctionDeclaration*> own_functions_;
    std::map<std::string, VariableDeclaration*> own_data_;
    std::vector<VariableDeclaration*> locals_;
    int own_names_ = 0, guard_names_ = 0;
};

} // namespace cb::build::front::cplusplus
