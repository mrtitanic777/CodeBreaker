// The parts source/plain_names.cpp and source/plain_data.cpp share.
#pragma once

#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "source/plain_names.hpp"

namespace cb::source::plain_names::internal {

// The words and numbers of a C text outside its strings, characters and comments, in order.
struct Token {
    std::size_t at = 0;
    std::string_view text;
    bool number = false;
};
std::vector<Token> tokens(std::string_view text);

struct Edit {
    std::size_t at = 0, length = 0;
    std::string text;
};
// `text` with the edits made; they are in order and do not overlap.
std::string edited(std::string_view text, const std::vector<Edit>& edits);

// The names in use, so that a new one is nobody else's.
class Names {
public:
    void use(std::string_view text);                         // every word of a C text
    bool has(std::string_view name) const { return used_.contains(name); }
    std::string unused(const std::string& wanted);           // `wanted`, or it with a number; in use from now on

private:
    std::set<std::string, std::less<>> used_;
};

// The names a call passes its arguments as, and the one type it passes each as, for the variables of one function: {variable: {names, types}}.
struct PassedAs {
    std::set<std::string> names, types;
};
std::map<std::string, PassedAs> passed_as(const readable::Sdk& sdk, std::string_view text);

// The variables, tables and strings (plain_data.cpp): the addresses in the texts and the header named, `made.data_file` written.
void name_data(Program& program, const Evidence& evidence, Names& names, Made& made);

}  // namespace cb::source::plain_names::internal
