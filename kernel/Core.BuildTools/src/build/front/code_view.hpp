// Debug information in the object file, as Microsoft's compilers of the time write it for CodeView 4 (/Z7, and /Zi, whose types are here too): the
// types of what a module defines, and its functions and variables with their places. One description for 16 and 32 bits.
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "build/front/object_file.hpp"
#include "build/front/unit.hpp"

namespace cb::build::front {

class CodeView {
public:
    // Where a variable of a function is.
    struct Place {
        enum class Kind : std::uint8_t { Frame, Register };
        Kind kind = Kind::Frame;
        int at = 0;             // from BP or EBP; or the register, by its number in the processor's instructions
    };
    struct Variable {
        const VariableDeclaration* declaration = nullptr;
        Place place;
    };
    struct Static {
        const VariableDeclaration* declaration = nullptr;
        int symbol = 0;         // of the object file
    };
    // A block with variables of its own, by its place in the function's code. The first one is the function itself.
    struct Block {
        const Scope* scope = nullptr;
        int outer = -1;
        std::uint32_t begin = 0, end = 0;
    };
    struct Function {
        const FunctionDeclaration* declaration = nullptr;
        int symbol = 0;
        std::uint32_t size = 0;
        std::uint32_t body = 0, end = 0;    // where the way in ends, and where the way out begins
        std::vector<Variable> variables;    // the parameters first
        std::vector<Static> statics;
        std::vector<Block> blocks;          // none: all variables are the function's
    };
    struct Part {
        std::vector<std::uint8_t> bytes;
        std::vector<ObjectFile::Reference> references;
    };
    struct Parts {
        Part symbols, types;
    };

    // `section_of`: the number of the object file's section for data of that name.
    CodeView(const Unit& unit, std::string_view object, std::function<int(const std::string&)> section_of);

    void function(const Function& f);
    void variable(const VariableDeclaration& v, int symbol);
    Parts finish();

private:
    using Index = std::uint16_t;
    class Record;

    void add(const Record& r);
    void place(Record& r, int symbol, std::uint32_t plus);
    void data(const VariableDeclaration& v, int symbol);
    void block(const Function& f, std::size_t number);

    Index number_of(const Type* t) const;
    Index modified(Index t, const Qualifiers& q);
    Index type(QualifiedType t);
    Index pointer(QualifiedType to, unsigned mode, const Type* member_of);
    std::optional<Index> based(Index to, const Based& on);
    Index type_of(const ValueDeclaration& d);
    Index function_type(const FunctionType& t, Name name, const FunctionDeclaration* member, bool by_pointer = false);
    Index this_pointer(QualifiedType to);
    Index array(QualifiedType t);
    Index record(const ClassDeclaration& c);
    struct Fields;
    void bases_of(const ClassDeclaration& c, std::uint32_t offset, Fields& to);
    void fields_of(const ClassDeclaration& c, std::uint32_t offset, Fields& to);
    void methods(const std::vector<const FunctionDeclaration*>& of_one_name, Fields& to);
    void nested_type(const Declaration& d, Fields& to);
    Index shape_of_table(const ClassDeclaration& c);
    Index enumeration(const EnumDeclaration& e);
    Index field_list(const std::vector<Record>& fields);
    std::string name_of(const ClassDeclaration& c) const;
    std::string name_of(const EnumDeclaration& e) const;
    std::string name_in_record(const Declaration& d, std::string name) const;
    static std::string whole_name(const Declaration& d, std::string name);
    std::string name_of(const FunctionDeclaration& f) const;
    static std::string member_name(const FunctionDeclaration& f);

    std::size_t reserve();
    Index fill(std::size_t number, Record r);
    Index made(Record r);

    const Unit& unit_;
    const bool is_16_;
    std::function<int(const std::string&)> section_of_;
    Part symbols_;
    std::vector<std::vector<std::uint8_t>> types_;          // each without its length
    std::map<std::size_t, int> segments_;                   // the types with the number of a segment in them, and its section
    std::map<std::vector<std::uint8_t>, Index> known_;
    std::map<const ClassDeclaration*, Index> records_;
    std::map<const EnumDeclaration*, Index> enumerations_;  // (C++)
    std::map<std::vector<std::uint8_t>, std::uint32_t> this_offsets_;  // of the first member function with a type
    std::map<const ClassDeclaration*, Name> given_names_;   // by a typedef, of those without one
    std::map<const VariableDeclaration*, Place> places_;    // of the function's that is described now
    bool only_known_ = false;                               // nothing is described for this alone
};

}  // namespace cb::build::front
