// What a listing says of an object file that is not in its bytes: gathered while the module is made (module.hpp), read by the listings.
#pragma once

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace cb::build::front {

struct ListingNotes {
    struct Variable {
        std::string name;               // as in the source
        bool in_register = false;
        std::int32_t at = 0;            // the register's number, or its place from (E)BP; in a function without a frame as if it had one
        std::uint32_t size = 0;
    };
    struct Line {
        std::uint32_t at = 0;           // in the function
        std::uint32_t line = 0;
        std::uint32_t file = 0;         // of `files`
    };
    struct Function {
        std::string name;               // as in the source
        int symbol = 0;                 // of the object file
        std::uint32_t size = 0;         // what follows only fills up to the next one
        std::uint32_t body = 0;         // where the way in ends
        bool has_frame = true;
        bool is_far = false;
        std::vector<Variable> variables;
        std::vector<Line> lines;
        std::uint32_t last_line = 0;    // of its closing brace
        bool is_of_source = false;      // ... which is in the source itself, not in a file it includes
    };
    // One that other functions can name, too: for /Fs.
    struct Name {
        std::string name;               // as in the source
        std::string type;               // `int`, `near pointer`, `struct/array`
        std::uint32_t size = 0;         // 0: a function
        int symbol = 0;                 // of the object file
    };
    // A value as the source gives it: a number of its size, a floating number, or a text.
    struct Value {
        enum class Kind : std::uint8_t { Number, Real, Text };
        Kind kind = Kind::Number;
        std::uint32_t size = 0;
    };

    std::vector<std::string> files;
    std::vector<Function> functions;                                    // as they were made
    std::vector<std::map<std::uint32_t, Value>> values;                 // of each section, by their places
    std::vector<Name> names;
    std::map<int, std::uint32_t> sizes;                                 // of the variables among the symbols
    std::set<int> far;                                                  // 16 bits: the symbols that are reached with a segment of their own
    std::map<int, std::uint32_t> taken;                                 // 32 bits: what a function takes from the stack on its way back, for those that do and where it is known

    void value(int section, std::uint32_t at, Value::Kind kind, std::uint32_t size) {
        if (values.size() <= static_cast<std::size_t>(section)) values.resize(static_cast<std::size_t>(section) + 1);
        values[static_cast<std::size_t>(section)].insert_or_assign(at, Value{kind, size});
    }
};

}  // namespace cb::build::front
