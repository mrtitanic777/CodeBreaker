// What Microsoft C's __asm knows of C and Open Watcom's assembler does not, said to it in its own words: members of records (b.x, [ebx].x, [ebx]tag.x),
// constants of enumerations, LENGTH, SIZE and TYPE.
#include "cvars.h"
#include "asmstmt.h"
#include "frontrun.hpp"

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace {

using Words = std::vector<std::string>;

std::string small( std::string_view s )
{
    std::string out( s );
    std::transform( out.begin(), out.end(), out.begin(), []( char c ) { return( c >= 'A' && c <= 'Z' ? static_cast<char>( c + 32 ) : c ); } );
    return( out );
}

bool is_name( std::string_view s )
{
    return( !s.empty() && ( s[0] == '_' || ( s[0] >= 'a' && s[0] <= 'z' ) || ( s[0] >= 'A' && s[0] <= 'Z' ) ) );
}

bool is_register( std::string_view word )
{
    static constexpr std::string_view names[] = { "al", "ah", "bl", "bh", "cl", "ch", "dl", "dh", "ax", "bx", "cx", "dx", "si", "di", "sp", "bp",
                                                  "eax", "ebx", "ecx", "edx", "esi", "edi", "esp", "ebp", "cs", "ds", "es", "ss", "fs", "gs" };
    return( std::find( std::begin( names ), std::end( names ), small( word ) ) != std::end( names ) );
}

class Operand {
public:
    Operand( FrontRun& front, Words& words ) : front_( front ), words_( words ) {}

    // Whether a size should be told is the caller's to say; the size of the member it names, or 0.
    target_size members()
    {
        target_size size = 0;
        for( std::size_t i = 0; i < words_.size(); ++i ) {
            if( words_[i] != "." || i + 1 >= words_.size() || !is_name( words_[i + 1] ) ) continue;
            TYPEPTR of = i == 0 ? NULL : before( i );
            target_size offset = 0;
            std::size_t end = i;
            TYPEPTR typ = of;
            while( end + 1 < words_.size() && words_[end] == "." ) {
                target_size at = 0;
                FIELDPTR f = NULL;
                if( typ != NULL ) f = member( typ, words_[end + 1], at );
                if( f == NULL && end == i ) f = any_member( words_[end + 1], at );
                if( f == NULL ) return( size );
                offset += at;
                typ = f->field_type;
                end += 2;
            }
            std::size_t begin = i;
            if( i > 1 && words_[i - 2] == "]" && is_name( words_[i - 1] ) ) --begin;        // ([ebx]tag.x)
            words_.erase( words_.begin() + static_cast<std::ptrdiff_t>( begin ), words_.begin() + static_cast<std::ptrdiff_t>( end ) );
            const std::string place[] = { "[", std::to_string( offset ), "]" };
            words_.insert( words_.begin() + static_cast<std::ptrdiff_t>( begin ), std::begin( place ), std::end( place ) );
            SkipTypedefs( typ );
            while( typ->decl_type == TYP_ARRAY ) {
                typ = typ->object;
                SkipTypedefs( typ );
            }
            size = typ->decl_type == TYP_STRUCT || typ->decl_type == TYP_UNION ? 0 : SizeOfArg( front_, typ );
            i = begin + 2;
        }
        return( size );
    }

    void constants()
    {
        for( std::size_t i = 0; i < words_.size(); ++i ) {
            if( !is_name( words_[i] ) ) continue;
            const std::string op = small( words_[i] );
            if( ( op == "length" || op == "size" || op == "type" ) && i + 1 < words_.size() && is_name( words_[i + 1] ) ) {
                TYPEPTR typ = type_of( words_[i + 1] );
                if( typ == NULL ) continue;
                SkipTypedefs( typ );
                const target_size whole = SizeOfArg( front_, typ );
                TYPEPTR one = typ;
                while( one->decl_type == TYP_ARRAY ) {
                    one = one->object;
                    SkipTypedefs( one );
                }
                const target_size each = SizeOfArg( front_, one );
                words_[i] = std::to_string( op == "size" ? whole : op == "type" ? each : each != 0 ? whole / each : 0 );
                words_.erase( words_.begin() + static_cast<std::ptrdiff_t>( i + 1 ) );
                continue;
            }
            const id_hash_idx hash = CalcHashID( words_[i].c_str() );
            if( SymLook( front_, hash, words_[i].c_str() ) != SYM_NULL ) continue;
            const ENUMPTR e = EnumLookup( front_, hash, words_[i].c_str() );
            if( e != NULL && !is_register( words_[i] ) ) words_[i] = std::to_string( static_cast<std::int32_t>( e->value.u._32[0] ) );
        }
    }

private:
    TYPEPTR type_of( const std::string& name )
    {
        const SYM_HANDLE sym = SymLook( front_, CalcHashID( name.c_str() ), name.c_str() );
        if( sym != SYM_NULL ) return( SymGetPtr( front_, sym )->sym_type );
        for( TAGPTR tag = front_.cvars.TagHash[CalcHashID( name.c_str() )]; tag != NULL; tag = tag->next_tag )
            if( name == tag->name ) return( tag->sym_type );
        return( NULL );
    }
    // The record that what stands before the point at `dot` is.
    TYPEPTR before( std::size_t dot )
    {
        std::size_t i = dot - 1;
        while( words_[i] == "]" ) {
            for( int deep = 0;; --i ) {
                deep += words_[i] == "]" ? 1 : words_[i] == "[" ? -1 : 0;
                if( deep == 0 || i == 0 ) break;
            }
            if( i == 0 ) return( NULL );
            --i;
        }
        if( !is_name( words_[i] ) || is_register( words_[i] ) ) return( NULL );
        TYPEPTR typ = type_of( words_[i] );
        return( typ );
    }
    static FIELDPTR member( TYPEPTR typ, const std::string& name, target_size& at )
    {
        SkipTypedefs( typ );
        while( typ->decl_type == TYP_ARRAY || typ->decl_type == TYP_POINTER ) {
            typ = typ->object;
            SkipTypedefs( typ );
        }
        if( typ->decl_type != TYP_STRUCT && typ->decl_type != TYP_UNION ) return( NULL );
        at = 0;
        return( SearchFields( &typ, &at, name.c_str() ) );
    }
    // (Microsoft asks that such a name be in one record only)
    FIELDPTR any_member( const std::string& name, target_size& at )
    {
        for( TAGPTR tag : front_.cvars.TagHash )
            for( ; tag != NULL; tag = tag->next_tag ) {
                if( tag->sym_type == NULL ) continue;
                if( const FIELDPTR f = member( tag->sym_type, name, at ) ) return( f );
            }
        return( NULL );
    }

    FrontRun& front_;
    Words& words_;
};

}  // namespace

void MicrosoftAsm( FrontRun& front, std::vector<std::string>& words )
{
    // (the scanner gives a point and the name behind it as one word)
    Words apart;
    for( const std::string& word : words ) {
        if( word.size() < 2 || word[0] != '.' || !is_name( std::string_view( word ).substr( 1 ) ) ) {
            apart.push_back( word );
            continue;
        }
        for( std::size_t at = 0; at < word.size(); ) {
            const std::size_t end = std::min( word.find( '.', at + 1 ), word.size() );
            apart.emplace_back( "." );
            apart.push_back( word.substr( at + 1, end - at - 1 ) );
            at = end;
        }
    }
    words = apart;
    std::size_t first = 0;
    while( first + 1 < words.size() && words[first + 1] == ":" ) first += 2;
    static constexpr std::string_view prefixes[] = { "rep", "repe", "repz", "repne", "repnz", "lock" };
    while( first < words.size() && std::find( std::begin( prefixes ), std::end( prefixes ), small( words[first] ) ) != std::end( prefixes ) ) ++first;
    if( first >= words.size() ) return;
    const std::string name = small( words[first] );
    ++first;
    std::vector<Words> operands( 1 );
    int deep = 0;
    for( std::size_t i = first; i < words.size(); ++i ) {
        deep += words[i] == "(" || words[i] == "[" ? 1 : words[i] == ")" || words[i] == "]" ? -1 : 0;
        if( words[i] == "," && deep == 0 ) operands.emplace_back();
        else operands.back().push_back( words[i] );
    }
    const bool by_register = operands.size() > 1 && std::any_of( operands.begin(), operands.end(), []( const Words& o ) { return( o.size() == 1 && is_register( o[0] ) ); } );
    const bool own_size = name == "lea" || ( by_register && name != "movsx" && name != "movzx" && !( name[0] == 's' || name.substr( 0, 2 ) == "rc" || name.substr( 0, 2 ) == "ro" ) );
    words.resize( first );
    for( std::size_t n = 0; n < operands.size(); ++n ) {
        Words& o = operands[n];
        Operand operand( front, o );
        const target_size size = operand.members();
        operand.constants();
        const bool told = std::any_of( o.begin(), o.end(), []( const std::string& w ) { return( small( w ) == "ptr" ); } );
        const char* kind = size == 1 ? "byte" : size == 2 ? "word" : size == 4 ? "dword" : size == 8 ? "qword" : NULL;
        // (sbb and sub, with a register, have its size)
        if( !told && !own_size && kind != NULL && !( by_register && ( name == "sbb" || name == "sub" ) ) ) o.insert( o.begin(), { kind, "ptr" } );
        if( n != 0 ) words.emplace_back( "," );
        words.insert( words.end(), o.begin(), o.end() );
    }
}
