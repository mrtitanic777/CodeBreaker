// The names the object file has for what is declared (names.hpp makes them out of simple parts).
//
//     const LinkerNames names(unit, "shapes.cpp");
//     names.of(function)      "?area@Circle@@UAENXZ"
//     names.of(variable)      "?count@@3HA", "_errno" for extern "C"
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "build/front/cplusplus/class_layout.hpp"
#include "build/front/cplusplus/names.hpp"
#include "build/front/declarations.hpp"
#include "build/front/unit.hpp"

namespace cb::build::front::cplusplus {

class LinkerNames {
public:
    // `source`: the file's name, which makes the names in a namespace without a name its own.
    explicit LinkerNames(const Unit& unit, std::string source = {})
        : unit_(unit), target_(unit.target), source_(std::move(source)) {}

    std::string of(const FunctionDeclaration& function) const;
    // The way into a virtual function from one table.
    std::string of(const VirtualEntry& entry) const;
    // `block`: for a static of a function, how many blocks were begun in the function before it, its body included.
    std::string of(const VariableDeclaration& variable, int block = 1) const;
    // A function the compiler makes for a class, public and called for an object: a deleting destructor and such.
    std::string of(const ClassDeclaration& c, decorated::Special special, const decorated::FunctionType& type,
                   bool is_virtual = false, const std::optional<decorated::Thunk>& thunk = {}) const;
    std::string virtual_table(const ClassDeclaration& c, const std::vector<const ClassDeclaration*>& path) const;
    std::string virtual_base_table(const ClassDeclaration& c, const std::vector<const ClassDeclaration*>& path) const;

    decorated::Compiler compiler() const;
    decorated::Name name(const ClassDeclaration& c) const;
    std::vector<decorated::Name> names(const std::vector<const ClassDeclaration*>& path) const;
    decorated::TypeRef type(QualifiedType type) const;
    decorated::FunctionType function_type(const FunctionDeclaration& function) const;

private:
    decorated::TypeRef pointed(QualifiedType to) const;
    decorated::Name around(const Scope* scope, int block) const;
    decorated::Part part(const Declaration& d, const std::vector<TemplateArgument*>& arguments) const;
    decorated::FunctionType function_type(const FunctionType& type, const ClassDeclaration* member_of) const;
    decorated::Function parts_of(const FunctionDeclaration& function) const;
    decorated::Reach data_reach(Distance distance) const;
    decorated::Reach code_reach(Distance distance) const;

    const Unit& unit_;
    const Target& target_;
    std::string source_;
};

} // namespace cb::build::front::cplusplus
