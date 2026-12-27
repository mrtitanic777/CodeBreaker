// translate/frontends/swift/sema.hpp -- what the names and expressions of a Swift program mean: the syntax tree made into typed.hpp's.
//
//     Sema sema(arena, {{prelude_body, "prelude.swift", true}, {body, "main.swift", false}});
//     const typed::Function* main = sema.main();          // cb::ParseError "file:line:column: message" for what does not fit
//     sema.check(function);                               // the body of a function `main` leads to, when it is first wanted
//
// The standard library's part that is known is written in Swift too (config/swift/prelude.swift) and read before the program. Generic
// code is checked for the types it is used with, each time anew. What is not supported yet is refused by name, never guessed.
#pragma once

#include <memory>
#include <string>
#include <vector>

#include "core/arena.hpp"
#include "translate/frontends/swift/typed.hpp"

namespace cb::translate::frontends::swift {

struct Source {
    Body body;
    std::string file;
    bool prelude = false;
    std::vector<const Decl*> local_types;   // those declared inside its functions (parser.hpp)
};

class Sema {
public:
    Sema(Arena& arena, std::vector<Source> sources);
    ~Sema();
    Sema(const Sema&) = delete;
    Sema& operator=(const Sema&) = delete;

    typed::Function* main();                                        // the program's top level, or its `@main` type's
    void check_all();                                               // every function of the program that has no type parameter

    // ---- what the lowering asks
    void check(const typed::Function* function);                    // makes its body, once
    const typed::Layout& layout(typed::Type type);
    const typed::Expr* initial(typed::Type type, std::uint32_t field);   // the value a field begins with
    const typed::Expr* initial(const typed::Global* global);
    std::vector<const typed::Function*> slots(typed::Type class_type);   // its functions that a class below overrides, in order; each as `class_type` has it
    std::uint32_t slot_of(const typed::Function* function);
    bool conforms(typed::Type type, const typed::Nominal* protocol);
    std::vector<typed::Requirement> requirements(typed::Type existential);
    const typed::Function* witness(typed::Type type, const typed::Requirement& requirement);
    const typed::Function* method(typed::Type type, std::string_view name, std::size_t params);   // one of its own, or null
    typed::Type optional_of(typed::Type type);
    typed::Type void_type();
    typed::Type named(std::string_view prelude_type, std::vector<typed::Type> args = {});
    const typed::Nominal* protocol(std::string_view name);
    std::string module_name() const;
    bool of_prelude(const typed::Function* function) const;
    bool is_default_hash(const Decl* decl) const;                    // the prelude's `hash(into:)`, which asks for the hash of the whole

    struct Impl;

private:
    std::unique_ptr<Impl> impl_;
};

}  // namespace cb::translate::frontends::swift
