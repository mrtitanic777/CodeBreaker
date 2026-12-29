/*
 * The number Microsoft's C compiler gives each name as it is declared: its code generator takes the order of operands and of registers from it
 * (build/codegen32/in_order.hpp). Labels it makes for itself, tags and strings take numbers too.
 */
#pragma once

#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

struct NameNumbers {
    static constexpr int FIRST = 105;       // of the first name of a file, with what CL defines

    int next = FIRST;
    bool had_function = false;
    bool declares_parameters = false;       // the names declared now are those of a function's own parameters
    std::unordered_map<unsigned, int> of_symbol;
    std::vector<std::pair<std::string, int>> parameters;    // of the declaration read last

    int count( int names = 1 )              // the first of them
    {
        const int first = next;
        next += names;
        return( first );
    }
    void declared( unsigned symbol, const char *name, bool is_static_local )
    {
        if( name == nullptr || name[0] == '\0' || name[0] == '.' ) return;
        if( declares_parameters ) {
            for( const auto& [known, number] : parameters )
                if( known == name ) {
                    of_symbol[symbol] = number;
                    return;
                }
        }
        const int first = count( is_static_local ? 2 : 1 );
        of_symbol[symbol] = is_static_local ? first + 1 : first;
    }
    void function_begins()
    {
        count( had_function ? 1 : 2 );
        had_function = true;
    }
    int number_of( unsigned symbol ) const
    {
        const auto at = of_symbol.find( symbol );
        return( at == of_symbol.end() ? 0 : at->second );
    }
};
