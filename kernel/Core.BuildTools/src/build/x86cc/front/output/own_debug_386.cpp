// Debug information as Visual C++ writes it into an object file with /Z7: types in .debug$T, symbols in .debug$S (CodeView 4).
#include "cvars.h"
#include "cg.h"
#include "cgdefs.h"
#include "cgswitch.h"
#include "cgprotos.h"
#include "feprotos.h"
#include "cgen.h"
#include "frontrun.hpp"

#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "own_debug_386.h"

namespace {

using Index = std::uint16_t;

class Record {
public:
    explicit Record( std::uint16_t kind ) { u16( kind ); }
    Record& u8( unsigned v ) { bytes.push_back( static_cast<char>( v ) ); return( *this ); }
    Record& u16( unsigned v ) { return( u8( v & 0xFF ).u8( v >> 8 & 0xFF ) ); }
    Record& u32( std::uint32_t v ) { return( u16( v & 0xFFFF ).u16( v >> 16 ) ); }
    Record& number( std::int64_t v )
    {
        if( v >= 0 && v < 0x8000 ) return( u16( static_cast<unsigned>( v ) ) );
        if( v >= -0x80 && v < 0 ) return( u16( 0x8000 ).u8( static_cast<unsigned>( v ) & 0xFF ) );
        if( v >= -0x8000 && v < 0 ) return( u16( 0x8001 ).u16( static_cast<unsigned>( v ) & 0xFFFF ) );
        if( v >= 0 && v < 0x10000 ) return( u16( 0x8002 ).u16( static_cast<unsigned>( v ) ) );
        return( u16( v < 0 ? 0x8003 : 0x8004 ).u32( static_cast<std::uint32_t>( v ) ) );
    }
    Record& name( std::string_view n )
    {
        n = n.substr( 0, 255 );
        u8( static_cast<unsigned>( n.size() ) );
        bytes += n;
        return( *this );
    }
    // Up to an address in fours, by bytes that say how many are left.
    Record& even( std::size_t before )
    {
        for( std::size_t left = ( 4 - ( bytes.size() + before ) % 4 ) % 4; left != 0; --left ) u8( 0xF0 + static_cast<unsigned>( left ) );
        return( *this );
    }
    std::string bytes;
};

void add( std::string& to, const Record& r )
{
    to.push_back( static_cast<char>( r.bytes.size() & 0xFF ) );
    to.push_back( static_cast<char>( r.bytes.size() >> 8 ) );
    to += r.bytes;
}

class Debug {
public:
    explicit Debug( FrontRun& front ) : front_( front )
    {
        add( out_.symbols, Record( 9 ).u32( 0 ).name( FEModuleName( front ) ) );
    }

    void function( const own_debug_function& f )
    {
        const SYMPTR sym = SymGetPtr( front_, static_cast<SYM_HANDLE>( f.symbol ) );
        Record r( sym->attribs.stg_class == SC_STATIC ? 0x204 : 0x205 );
        r.u32( 0 ).u32( 0 ).u32( 0 ).u32( static_cast<std::uint32_t>( f.size ) ).u32( static_cast<std::uint32_t>( f.body ) ).u32( static_cast<std::uint32_t>( f.end ) );
        placed( r, f.symbol );
        r.u16( type( sym->sym_type ) ).u8( 0 ).name( sym->name );
        add( out_.symbols, r );
        for( const own_debug_function::local& l : f.locals ) {
            const SYMPTR s = SymGetPtr( front_, static_cast<SYM_HANDLE>( l.symbol ) );
            if( s->name == NULL || *s->name == '\0' || *s->name == '.' ) continue;
            add( out_.symbols, Record( 0x200 ).u32( static_cast<std::uint32_t>( l.offset ) ).u16( type( s->sym_type ) ).name( s->name ) );
        }
        for( void* s : f.statics ) data( static_cast<SYM_HANDLE>( s ) );
        add( out_.symbols, Record( 6 ) );
    }

    void write()
    {
        for( SYM_HANDLE h = front_.cvars.GlobalSym; h != SYM_NULL; ) {
            const SYMPTR s = SymGetPtr( front_, h );
            const SYM_HANDLE next = s->handle;
            if( ( s->flags & SYM_FUNCTION ) == 0 && s->attribs.stg_class != SC_EXTERN && s->attribs.stg_class != SC_TYPEDEF && s->name != NULL ) data( h );
            h = next;
        }
        for( const auto& [n, t] : named_ ) add( out_.symbols, Record( 4 ).u16( t ).name( n ) );
        add( out_.symbols, Record( 1 ).u8( 4 ).u8( 0 ).u8( 0 ).u8( 0 ).name( "CodeBreaker C" ) );
        for( const std::string& t : types_ ) out_.types += t;
        const char signature[] = { 1, 0, 0, 0 };
        out_.types.insert( 0, signature, 4 );
        out_.symbols.insert( 0, signature, 4 );
        for( own_debug::place& p : out_.places ) p.at += 4;
        write_own_debug( *front_.back, out_ );
    }

private:
    void placed( Record& r, void* symbol )
    {
        out_.places.push_back( { out_.symbols.size() + 2 + r.bytes.size(), own_debug_symbol( *front_.back, symbol ) } );
        r.u32( 0 ).u16( 0 );
    }
    void data( SYM_HANDLE h )
    {
        const SYMPTR s = SymGetPtr( front_, h );
        const bool of_thread = ( FEAttr( front_, static_cast<cg_sym_handle>( h ) ) & FE_THREAD_DATA ) != 0;
        Record r( ( of_thread ? 0x20E : 0x201 ) + ( s->attribs.stg_class == SC_STATIC ? 0 : 1 ) );
        placed( r, h );
        r.u16( type( s->sym_type ) ).name( s->name );
        add( out_.symbols, r );
    }

    // --- types ---
    std::size_t reserve() { types_.emplace_back(); return( types_.size() - 1 ); }
    static Index index_of( std::size_t n ) { return( static_cast<Index>( 0x1000 + n ) ); }
    void fill( std::size_t n, Record& r )
    {
        r.even( 2 );
        types_[n].clear();
        add( types_[n], r );
    }
    Index made( Record r )
    {
        r.even( 2 );
        const auto known = known_.find( r.bytes );
        if( known != known_.end() ) return( known->second );
        const std::size_t n = reserve();
        add( types_[n], r );
        return( known_[r.bytes] = index_of( n ) );
    }
    // A pointer to a type of the processor's has a number of its own.
    Index pointer_to( Index t, bool is_const )
    {
        if( t < 0x100 && !is_const ) return( static_cast<Index>( 0x400 | t ) );
        return( made( Record( 2 ).u16( 0x0A | ( is_const ? 0x400 : 0 ) ).u16( t ) ) );
    }

    Index type( TYPEPTR typ )
    {
        while( typ->decl_type == TYP_TYPEDEF ) {
            const SYMPTR s = SymGetPtr( front_, typ->u.typedefn );
            const std::string n = s->name != NULL ? s->name : "";
            const TYPEPTR of = typ->object;
            if( !n.empty() && named_.count( n ) == 0 ) {
                named_[n] = 0;
                named_[n] = type( of );
            }
            typ = of;
        }
        switch( typ->decl_type ) {
        case TYP_BOOL: case TYP_UCHAR: return( 0x20 );
        case TYP_CHAR: return( 0x70 );
        case TYP_WCHAR: return( 0x71 );
        case TYP_SHORT: return( 0x11 );
        case TYP_USHORT: return( 0x21 );
        case TYP_INT: case TYP_ENUM: return( 0x74 );
        case TYP_UINT: return( 0x75 );
        case TYP_LONG: return( 0x12 );
        case TYP_ULONG: return( 0x22 );
        case TYP_LONG64: return( 0x76 );
        case TYP_ULONG64: return( 0x77 );
        case TYP_FLOAT: return( 0x40 );
        case TYP_DOUBLE: case TYP_LONG_DOUBLE: return( 0x41 );
        case TYP_VOID: return( 3 );
        case TYP_POINTER: {
            const type_modifiers flags = typ->u.p.decl_flags;
            Index to = type( typ->object );
            if( flags & ( FLAG_CONST | FLAG_VOLATILE ) ) to = made( Record( 1 ).u16( ( flags & FLAG_CONST ? 1 : 0 ) | ( flags & FLAG_VOLATILE ? 2 : 0 ) ).u16( to ) );
            return( pointer_to( to, false ) );
        }
        case TYP_ARRAY: {
            const Index of = type( typ->object );
            return( made( Record( 3 ).u16( of ).u16( 0x11 ).number( static_cast<std::int64_t>( SizeOfArg( front_, typ ) ) ).name( "" ) ) );
        }
        case TYP_FUNCTION: {
            std::vector<Index> parms;
            for( const TYPEPTR* p = typ->u.fn.parms; p != NULL && *p != NULL; ++p )
                if( ( *p )->decl_type == TYP_DOT_DOT_DOT ) parms.push_back( 0 );
                else if( ( *p )->decl_type != TYP_VOID ) parms.push_back( type( *p ) );
            const Index result = type( typ->object );
            Record list( 0x201 );
            list.u16( static_cast<unsigned>( parms.size() ) );
            for( const Index p : parms ) list.u16( p );
            const Index arguments = made( list );
            const type_modifiers convention = typ->u.fn.decl_flags & MASK_LANGUAGES;
            return( made( Record( 8 ).u16( result ).u8( convention == FLAG_STDCALL ? 7 : convention == FLAG_FASTCALL ? 4 : 0 ).u8( 0 ).u16( static_cast<unsigned>( parms.size() ) ).u16( arguments ) ) );
        }
        case TYP_STRUCT: case TYP_UNION: return( record( typ ) );
        default: return( 0 );
        }
    }
    static void field( std::string& fields, Record& r )
    {
        r.even( 0 );
        fields += r.bytes;
    }
    Index record( TYPEPTR typ )
    {
        const TAGPTR tag = typ->u.tag;
        const auto known = records_.find( tag );
        if( known != records_.end() ) return( known->second );
        const std::size_t n = reserve();
        records_[tag] = index_of( n );
        std::string fields;
        unsigned count = 0;
        for( FIELDPTR f = tag->u.field_list; f != NULL; f = f->next_field ) {
            TYPEPTR of = f->field_type;
            SkipTypedefs( of );
            Index t;
            if( of->decl_type == TYP_FIELD || of->decl_type == TYP_UFIELD ) {
                t = made( Record( 0x206 ).u8( of->u.f.field_width ).u8( of->u.f.field_start ).u16( type( GetType( front_, of->u.f.field_type ) ) ) );
            } else t = type( f->field_type );
            Record member( 0x406 );
            member.u16( t ).u16( 3 ).number( f->offset ).name( f->name );
            field( fields, member );
            ++count;
        }
        Record list( 0x204 );
        list.bytes += fields;
        const Index members = made( list );
        const bool is_union = typ->decl_type == TYP_UNION;
        Record r( is_union ? 6 : 5 );
        r.u16( count ).u16( members ).u16( tag->size == 0 ? 0x80 : 0 );      // (0x80: not defined here)
        if( !is_union ) r.u16( 0 ).u16( 0 );
        const std::string id = *tag->name != '\0' ? tag->name : "__unnamed";
        r.number( tag->size ).name( id );
        fill( n, r );
        if( *tag->name != '\0' && named_.count( id ) == 0 ) named_[id] = index_of( n );
        return( index_of( n ) );
    }

    FrontRun& front_;
    own_debug out_;
    std::vector<std::string> types_;             // each with its length before it
    std::map<std::string, Index> known_;
    std::map<const void*, Index> records_;
    std::map<std::string, Index> named_;         // S_UDT
};

Debug& debug_of( FrontRun& front )
{
    if( front.cgen.OwnDebug == NULL ) front.cgen.OwnDebug = new Debug( front );
    return( *static_cast<Debug*>( front.cgen.OwnDebug ) );
}

}  // namespace

void add_own_debug( FrontRun& front, const own_debug_function& function )
{
    if( front.cvars.CompFlags.own_debug_lines && function.lines.first != 0 ) write_own_lines( *front.back, function.symbol, function.start, function.size, function.lines );
    if( front.cvars.CompFlags.own_debug_symbols ) debug_of( front ).function( function );
}

void write_own_debug_386( FrontRun& front )
{
    if( !front.cvars.CompFlags.own_debug_symbols ) return;
    debug_of( front ).write();
    delete static_cast<Debug*>( front.cgen.OwnDebug );
    front.cgen.OwnDebug = NULL;
}
