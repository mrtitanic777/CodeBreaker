// The syntax tree of any function, given to the generator that takes them all (build/codegen32/whole.hpp).
#include "cvars.h"
#include "cg.h"
#include "cgdefs.h"
#include "cgswitch.h"
#include "cgprotos.h"
#include "feprotos.h"
#include "cmacadd.h"
#include "cgen.h"
#include "cfeinfo.h"
#include "frontrun.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "own_code.h"
#include "own_debug_386.h"
#include "build/codegen32/names.hpp"
#include "build/codegen32/whole.hpp"

namespace whole = cb::build::codegen32::whole;
using cb::build::codegen32::ObjectName;
using cb::build::codegen32::RegSet;
using cb::build::codegen16::SymbolId;
using whole::Node;
using whole::Op;
using whole::Step;
using whole::Type;

namespace {

namespace r32 = cb::build::codegen32;

// Thrown for what 32-bit C of Microsoft's has not: far pointers, and conventions of Open Watcom's own.
class NotTaken : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

class Adapter {
public:
    Adapter( FrontRun& front, SYM_HANDLE function ) : front_( front ), function_( function ) {}

    TREEPTR run( TREEPTR tree )
    {
        about_the_function();
        first_line_ = static_cast<int>( SymGetPtr( front_, function_ )->src_loc.line );
        for( tree = tree->left; tree != NULL; tree = tree->left ) {
            const int line = static_cast<int>( tree->op.u2.src_loc.line );
            const std::size_t before = f_.body.size();
            const bool ends = statement( tree );
            if( line >= last_line_ && f_.body.size() > before ) {
                if( line != last_line_ ) f_.body[before].line = line;
                last_line_ = line;
            }
            if( ends ) {
                if( line > last_line_ ) f_.end_line = last_line_ = line;
                break;
            }
        }
        if( tree == NULL ) throw NotTaken( "no end" );
        if( !f_.scopes.empty() ) unwind_jumps();
        const bool shows = own_code_flag( front_, "CB_OWN_CODE_SHOW" );
        std::string steps;
        if( !f_.scopes.empty() ) f_.scope_table = text_name( new_label(), SEG_CONST2 );
        whole::Result made = whole::generate( f_, shows ? &steps : nullptr );
        if( shows ) std::fprintf( stderr, "== %s\n%s", SymGetPtr( front_, function_ )->name, steps.c_str() );
        const unsigned start = write_own_code( *front_.back, function_, made.code, names_ );
        if( front_.cvars.CompFlags.own_debug_lines ) debug( made, start );
        if( !made.scopes.empty() ) write_scopes( made.scopes );
        return( tree );
    }

private:
    // --- types ---
    static Type type_of_kind( cg_type t )
    {
        switch( t ) {
        case TY_INT_1: return( Type::I8 );
        case TY_UINT_1: return( Type::U8 );
        case TY_INT_2: return( Type::I16 );
        case TY_UINT_2: return( Type::U16 );
        case TY_INT_4: case TY_INTEGER: return( Type::I32 );
        case TY_UINT_4: case TY_UNSIGNED: case TY_NEAR_POINTER: case TY_NEAR_CODE_PTR: case TY_POINTER: case TY_CODE_PTR: return( Type::U32 );
        case TY_INT_8: return( Type::I64 );
        case TY_UINT_8: return( Type::U64 );
        case TY_SINGLE: return( Type::F32 );
        case TY_DOUBLE: return( Type::F64 );
        default: throw NotTaken( "a type of its own" );
        }
    }
    static bool is_record( TYPEPTR typ )
    {
        SkipTypedefs( typ );
        return( typ->decl_type == TYP_ARRAY || typ->decl_type == TYP_STRUCT || typ->decl_type == TYP_UNION || typ->decl_type == TYP_FCOMPLEX || typ->decl_type == TYP_DCOMPLEX || typ->decl_type == TYP_LDCOMPLEX );
    }
    static bool is_field( TYPEPTR typ )
    {
        SkipTypedefs( typ );
        return( typ->decl_type == TYP_FIELD || typ->decl_type == TYP_UFIELD );
    }
    Type type_of( TYPEPTR typ )
    {
        SkipTypedefs( typ );
        if( is_record( typ ) ) return( Type::Record );
        switch( typ->decl_type ) {
        case TYP_VOID: return( Type::Void );
        case TYP_FUNCTION: return( Type::U32 );      // (its address)
        case TYP_POINTER: if( ( typ->u.p.decl_flags & FLAG_BASED ) != 0 && typ->u.p.based_kind != BASED_VAR ) throw NotTaken( "a based pointer" ); break;
        default: break;
        }
        return( type_of_kind( CGenType( front_, typ ) ) );
    }
    int size_of( TYPEPTR typ )
    {
        SkipTypedefs( typ );
        return( static_cast<int>( SizeOfArg( front_, typ ) ) );
    }
    static void near_only( op_flags flags ) { if( Far16Pointer( flags ) || ( flags & ( OPFLAG_HUGEPTR | OPFLAG_FARPTR ) ) != 0 ) throw NotTaken( "a far pointer" ); }

    // --- names ---
    SymbolId name( const ObjectName& n )
    {
        for( std::size_t i = 0; i < names_.size(); ++i )
            if( names_[i].kind == n.kind && names_[i].symbol == n.symbol && names_[i].label == n.label ) return( static_cast<SymbolId>( i + 1 ) );
        names_.push_back( n );
        return( static_cast<SymbolId>( names_.size() ) );
    }
    SymbolId symbol( SYM_HANDLE handle )
    {
        const bool of_thread = ( FEAttr( front_, static_cast<cg_sym_handle>( handle ) ) & FE_THREAD_DATA ) != 0;
        return( name( { of_thread ? ObjectName::Kind::Thread : ObjectName::Kind::Symbol, handle, nullptr, 0 } ) );
    }
    SymbolId text_name( back_handle label, segment_id segment ) { return( name( { ObjectName::Kind::Text, nullptr, label, static_cast<int>( segment ) } ) ); }
    // A name of the library's.
    SymbolId routine( const char* id )
    {
        for( SYM_HANDLE h = front_.cvars.SpecialSyms; h != SYM_NULL; ) {
            const SYMPTR s = SymGetPtr( front_, h );
            if( s->name != NULL && ( s->mods & FLAG_CDECL ) != 0 && std::strcmp( s->name, id ) == 0 ) return( symbol( h ) );
            h = s->handle;
        }
        const SYM_HANDLE h = MakeFunction( front_, id, TypeNode( front_, TYP_FUNCTION, GetType( front_, TYP_INT ) ) );
        SYM_ENTRY sym;
        SymGet( front_, &sym, h );
        sym.mods |= FLAG_CDECL;
        SymReplace( front_, &sym, h );
        return( symbol( h ) );
    }

    void debug( const whole::Result& made, unsigned start )
    {
        own_debug_function d;
        d.symbol = function_;
        d.start = start;
        d.size = made.code.bytes.size();
        d.body = made.body;
        d.end = made.end;
        std::map<int, SYM_HANDLE> in_order;
        for( const auto& [handle, n] : locals_ ) in_order.emplace( n, handle );
        for( const auto& [n, handle] : in_order )
            if( static_cast<std::size_t>( n ) < made.places.size() ) d.locals.push_back( { handle, made.places[static_cast<std::size_t>( n )] } );
        for( const ObjectName& n : names_ ) {
            if( n.symbol == nullptr ) continue;
            const SYMPTR s = SymGetPtr( front_, static_cast<SYM_HANDLE>( n.symbol ) );
            if( s->level != 0 && s->attribs.stg_class == SC_STATIC && ( s->flags & SYM_FUNCTION ) == 0 && s->name != NULL ) d.statics.push_back( n.symbol );
        }
        d.lines.first = static_cast<unsigned>( first_line_ );
        d.lines.last = static_cast<unsigned>( last_line_ );
        for( const whole::Result::Line& l : made.lines ) d.lines.lines.emplace_back( l.at, static_cast<unsigned>( l.line ) );
        add_own_debug( front_, d );
    }

    // --- data ---
    back_handle new_label()
    {
        const back_handle label = BENewBack( *front_.back, NULL );
        auto* kept = static_cast<try_table_back_handles*>( CMemAlloc( front_, sizeof( try_table_back_handles ) ) );      // (freed with the module)
        kept->back_handle = label;
        kept->next = front_.cgen.TryTableBackHandles;
        front_.cgen.TryTableBackHandles = kept;
        return( label );
    }
    SymbolId number( double value, bool single )
    {
        std::string bytes( single ? 4 : 8, '\0' );
        if( single ) {
            const float f = static_cast<float>( value );
            std::memcpy( bytes.data(), &f, 4 );
        } else std::memcpy( bytes.data(), &value, 8 );
        const auto known = numbers_.find( bytes );
        if( known != numbers_.end() ) return( known->second );
        const back_handle label = new_label();
        const segment_id old = BESetSeg( *front_.back, SEG_CONST2 );
        DGAlign( *front_.back, static_cast<uint>( bytes.size() ) );
        DGLabel( *front_.back, label );
        DGBytes( *front_.back, static_cast<unsigned_32>( bytes.size() ), bytes.data() );
        BESetSeg( *front_.back, old );
        return( numbers_[bytes] = text_name( label, SEG_CONST2 ) );
    }
    // What __except_handler3 reads: for each scope the one around it, its filter, its handler.
    void write_scopes( const std::vector<whole::ScopeEntry>& scopes )
    {
        const back_handle table = names_[f_.scope_table - 1].label;
        const back_handle code = FEBack( front_, static_cast<cg_sym_handle>( function_ ) );
        const segment_id segment = FESegID( front_, static_cast<cg_sym_handle>( function_ ) );
        const segment_id old = BESetSeg( *front_.back, SEG_CONST2 );
        DGAlign( *front_.back, 8 );
        DGLabel( *front_.back, table );
        for( const whole::ScopeEntry& s : scopes ) {
            DGInteger( *front_.back, static_cast<unsigned_32>( s.parent ), TY_INTEGER );
            if( s.is_finally ) DGInteger( *front_.back, 0, TY_INTEGER );
            else DGBackPtr( *front_.back, code, segment, static_cast<signed_32>( s.filter ), TY_CODE_PTR );
            DGBackPtr( *front_.back, code, segment, static_cast<signed_32>( s.handler ), TY_CODE_PTR );
        }
        BESetSeg( *front_.back, old );
    }

    int local( SYM_HANDLE handle, const SYM_ENTRY& sym )
    {
        const auto known = locals_.find( handle );
        if( known != locals_.end() ) return( known->second );
        whole::Local l;
        l.size = size_of( sym.sym_type );
        f_.locals.push_back( l );
        const int n = static_cast<int>( f_.locals.size() ) - 1;
        locals_.emplace( handle, n );
        return( n );
    }

    // --- the function ---
    struct Convention {
        bool callee_pops = false;
        bool fastcall = false;
        const whole::Passing* passing = nullptr;      // when it is not one of Microsoft's
        bool by_place = false;                        // ... a record or a float comes back where the caller says
    };
    struct Register {
        hw_reg_set set;
        whole::Part part;
    };
    // The registers for arguments and results, in the order they are chosen.
    static const std::vector<Register>& registers()
    {
        static const std::vector<Register> all = {
            { HW_D( HW_EAX ), { r32::EAX } }, { HW_D( HW_EDX ), { r32::EDX } }, { HW_D( HW_EBX ), { r32::EBX } }, { HW_D( HW_ECX ), { r32::ECX } },
            { HW_D( HW_ESI ), { r32::ESI } }, { HW_D( HW_EDI ), { r32::EDI } }, { HW_D( HW_EBP ), { r32::EBP } },
            { HW_D( HW_AX ), { r32::EAX, 2 } }, { HW_D( HW_DX ), { r32::EDX, 2 } }, { HW_D( HW_BX ), { r32::EBX, 2 } }, { HW_D( HW_CX ), { r32::ECX, 2 } },
            { HW_D( HW_SI ), { r32::ESI, 2 } }, { HW_D( HW_DI ), { r32::EDI, 2 } },
            { HW_D( HW_AL ), { r32::EAX, 1 } }, { HW_D( HW_AH ), { r32::EAX, 1, true } }, { HW_D( HW_DL ), { r32::EDX, 1 } }, { HW_D( HW_DH ), { r32::EDX, 1, true } },
            { HW_D( HW_BL ), { r32::EBX, 1 } }, { HW_D( HW_BH ), { r32::EBX, 1, true } }, { HW_D( HW_CL ), { r32::ECX, 1 } }, { HW_D( HW_CH ), { r32::ECX, 1, true } },
        };
        return( all );
    }
    // The registers of `set` that are free for a value of `bytes`; none when they do not do.
    static whole::Parts chosen( const hw_reg_set& set, const hw_reg_set& used, int bytes )
    {
        const auto is_free = [&]( const whole::Part& p ) {
            for( const Register& r : registers() )
                if( r.part == p ) return( HwSubset( set, r.set ) && !HwOvlap( used, r.set ) );
            return( false );
        };
        const auto pair = [&]( int size ) -> whole::Parts {
            static constexpr r32::Reg pairs[][2] = {      // (low, high)
                { r32::EAX, r32::EDX }, { r32::EBX, r32::ECX }, { r32::EAX, r32::ECX }, { r32::ESI, r32::ECX }, { r32::EBX, r32::EDX },
                { r32::EAX, r32::EDI }, { r32::EDI, r32::ECX }, { r32::ESI, r32::EDX }, { r32::EBX, r32::EDI }, { r32::EAX, r32::ESI },
                { r32::EDX, r32::ECX }, { r32::EDI, r32::EDX }, { r32::ESI, r32::EDI }, { r32::EBX, r32::ESI }, { r32::EAX, r32::EBX },
            };
            for( const auto& p : pairs ) {
                const whole::Part low{ p[0], size }, high{ p[1], size };
                if( is_free( low ) && is_free( high ) ) return( whole::Parts{ low, high } );
            }
            return( whole::Parts{} );
        };
        if( bytes > 4 ) return( pair( 4 ) );
        for( const Register& r : registers() ) {
            if( !is_free( r.part ) ) continue;
            if( bytes == 4 && r.part.size == 2 )
                if( const whole::Parts two = pair( 2 ); !two.empty() ) return( two );
            return( whole::Parts{ r.part } );
        }
        return( whole::Parts{} );
    }
    static void take( hw_reg_set& used, const whole::Parts& parts )
    {
        for( const whole::Part& p : parts )
            for( const Register& r : registers() )
                if( r.part == p ) HwTurnOn( used, r.set );
    }
    static bool same_set( const hw_reg_set& a, const hw_reg_set& b ) { return( HwSubset( a, b ) && HwSubset( b, a ) ); }
    // A convention that Microsoft C has not: `#pragma aux`, __watcall, __pascal and their like. `given`: the arguments' types; those in registers are chosen as Open Watcom does.
    const whole::Passing& passing_of( const aux_info& inf, call_class cclass, call_class_target target, bool in_line, const std::vector<Type>& given, Type result, int result_size, bool& by_place )
    {
        whole::Passing& p = passings_.emplace_back();
        p.first_to_last = ( cclass & FECALL_GEN_REVERSE_PARMS ) != 0;
        p.reserves = ( target & FECALL_X86_PARMS_STACK_RESERVE ) != 0;
        p.arguments.resize( given.size() );
        hw_reg_set used, passed;
        HW_CAsgn( used, HW_EMPTY );
        HW_CAsgn( passed, HW_EMPTY );
        int floats = 0;
        const hw_reg_set* const table = inf.parms;
        const hw_reg_set* entry = table;
        const bool starts_again = in_line || table == FastcallInfo( front_ ).parms || ( target & FECALL_X86_PARMS_PREFER_REGS ) != 0;
        for( std::size_t k = 0; k < given.size() && entry != NULL; ++k ) {
            const std::size_t i = p.first_to_last ? given.size() - 1 - k : k;
            const Type type = given[i];
            if( type == Type::Record ) {
                if( !starts_again && !HW_CEqual( *entry, HW_EMPTY ) ) ++entry;
                continue;
            }
            if( starts_again ) entry = table;
            for( ; !HW_CEqual( *entry, HW_EMPTY ) && p.arguments[i].empty(); ++entry ) {
                if( whole::is_float( type ) && HW_COvlap( *entry, HW_FLTS ) && floats < ( in_line ? 4 : 7 ) ) {
                    ++floats;
                    p.arguments[i] = { whole::Part{} };
                } else if( !whole::is_float( type ) || in_line ) p.arguments[i] = chosen( *entry, used, whole::size_of( type ) );
                if( !p.arguments[i].empty() ) break;
            }
            take( used, p.arguments[i] );
        }
        // the result
        const bool is_record = result == Type::Record;
        const bool as_microsoft = ( target & FECALL_X86_ROUTINE_RETURN ) != 0
            || ( ( target & ( FECALL_X86_SPECIAL_STRUCT_RETURN | FECALL_X86_NO_STRUCT_REG_RETURNS ) ) == FECALL_X86_SPECIAL_STRUCT_RETURN && HW_CEqual( inf.streturn, HW_EMPTY ) );
        by_place = is_record ? !as_microsoft && ( ( target & FECALL_X86_NO_STRUCT_REG_RETURNS ) != 0 || ( result_size != 1 && result_size != 2 && result_size != 4 ) )
                             : whole::is_float( result ) && !in_line && ( target & FECALL_X86_NO_FLOAT_REG_RETURNS ) != 0;
        if( by_place ) {
            hw_reg_set place;
            HW_CAsgn( place, HW_ESI );
            if( target & FECALL_X86_SPECIAL_STRUCT_RETURN ) place = inf.streturn;
            const whole::Parts where = chosen( place, passed, 4 );
            if( where.size() == 1 && where[0].size == 4 ) p.record = where[0].reg;
            take( used, where );
        } else if( result != Type::Void && ( !whole::is_float( result ) || ( target & FECALL_X86_NO_8087_RETURNS ) != 0 ) ) {
            const int bytes = is_record ? result_size : whole::size_of( result );
            hw_reg_set none;
            HW_CAsgn( none, HW_EMPTY );
            if( target & FECALL_X86_SPECIAL_RETURN ) p.result = chosen( inf.returns, none, bytes );
            if( p.result.empty() ) {
                p.result = { { r32::EAX } };
                if( bytes > 4 ) p.result.push_back( { r32::EDX } );
            }
            if( p.result[0].reg == r32::EBP ) throw NotTaken( "a result in EBP" );
        }
        // what is left as it was
        const bool exact = ( target & FECALL_X86_MODIFY_EXACT ) != 0;
        for( const Register& r : registers() )
            if( r.part.size == 4 && HwSubset( inf.save, r.set ) && ( exact || !HwOvlap( used, r.set ) ) ) p.keeps = static_cast<RegSet>( p.keeps | r32::bit( r.part.reg ) );
        const auto changes = [&]( r32::Reg reg ) { p.keeps = static_cast<RegSet>( p.keeps & ~r32::bit( reg ) ); };
        for( const whole::Part& part : p.result ) changes( part.reg );
        if( result == Type::Void || by_place ) changes( r32::EAX );
        const bool tells_segments = HW_CSubset( inf.save, HW_SS );
        p.loses_ds = tells_segments && !HW_CSubset( inf.save, HW_DS );
        p.loses_es = tells_segments && !HW_CSubset( inf.save, HW_ES );
        return( p );
    }
    bool is_microsofts( const aux_info& inf, call_class cclass, call_class_target target, Type result )
    {
        if( ( cclass & FECALL_GEN_REVERSE_PARMS ) != 0 || !HW_CEqual( inf.returns, HW_EMPTY ) || !same_set( inf.save, CdeclInfo( front_ ).save ) ) return( false );
        if( inf.parms != NULL && !HW_CEqual( *inf.parms, HW_EMPTY ) ) return( false );
        if( target & ( FECALL_X86_PARMS_STACK_RESERVE | FECALL_X86_NO_FLOAT_REG_RETURNS | FECALL_X86_NO_8087_RETURNS ) ) return( false );
        return( result != Type::Record || ( target & FECALL_X86_ROUTINE_RETURN ) != 0
          || ( HW_CEqual( inf.streturn, HW_EMPTY ) && ( target & ( FECALL_X86_SPECIAL_STRUCT_RETURN | FECALL_X86_NO_STRUCT_REG_RETURNS ) ) == FECALL_X86_SPECIAL_STRUCT_RETURN ) );
    }
    Convention convention_of( SYM_HANDLE handle, const std::vector<Type>& given, bool more, Type result, int result_size )
    {
        auto cclass = static_cast<call_class>( reinterpret_cast<pointer_uint>( FEAuxInfo( front_, handle, FEINF_CALL_CLASS ) ) );
        const auto target = static_cast<call_class_target>( reinterpret_cast<pointer_uint>( FEAuxInfo( front_, handle, FEINF_CALL_CLASS_TARGET ) ) );
        if( target & ( FECALL_X86_INTERRUPT | FECALL_X86_FAR_CALL | FECALL_X86_FAR16_CALL ) ) throw NotTaken( "a far function" );
        SYM_ENTRY sym;
        const aux_info* inf = FindInfo( front_, &sym, handle );
        const bool of_fastcall = inf == &FastcallInfo( front_ ) || ( inf == &DefaultInfo( front_ ) && front_.callinfo.DftCallConv == &FastcallInfo( front_ ) );
        const bool fastcall = of_fastcall && !VarFunc( front_, &sym );
        Convention c{ ( cclass & FECALL_GEN_CALLER_POPS ) == 0, fastcall };
        if( of_fastcall || is_microsofts( *inf, cclass, target, result ) ) return( c );
        more = more || VarFunc( front_, &sym );
        aux_info own = *inf;
        if( more ) {
            own.parms = CdeclInfo( front_ ).parms;
            cclass = static_cast<call_class>( cclass & ~FECALL_GEN_REVERSE_PARMS );
        }
        c.passing = &passing_of( own, cclass, target, false, given, result, result_size, c.by_place );
        return( c );
    }

    void about_the_function()
    {
        SYM_ENTRY sym;
        SymGet( front_, &sym, function_ );
        TYPEPTR typ = sym.sym_type;
        SkipTypedefs( typ );
        f_.result = type_of( typ->object );
        if( f_.result == Type::Record ) f_.result_size = size_of( typ->object );
        std::vector<std::pair<int, Type>> parameters;      // its local, its type
        std::vector<Type> given;
        for( SYM_HANDLE h = sym.u.func.parms; h != SYM_NULL; ) {
            SYM_ENTRY p;
            SymGet( front_, &p, h );
            if( p.sym_type->decl_type == TYP_DOT_DOT_DOT ) break;
            Type type = type_of( p.sym_type );
            parameters.emplace_back( local( h, p ), type );
            if( type != Type::Record && whole::size_of( type ) < 4 ) type = Type::I32;
            given.push_back( type );
            h = p.handle;
        }
        const Convention convention = convention_of( function_, given, false, f_.result, f_.result_size );
        f_.passing = convention.passing;
        if( convention.by_place ) {
            f_.result_by_pointer = true;
            if( f_.result != Type::Record ) {      // (a float)
                float_result_ = std::exchange( f_.result, Type::Record );
                f_.result_size = whole::size_of( float_result_ );
            }
        }
        f_.naked = ( FEAttr( front_, static_cast<cg_sym_handle>( function_ ) ) & FE_NAKED ) != 0;
        f_.optimize = ( front_.cvars.GenSwitches & CGSW_GEN_NO_OPTIMIZATION ) == 0;
        f_.framed = ( front_.cvars.TargetSwitches & CGSW_X86_NEED_STACK_FRAME ) != 0;
        f_.old_handler = front_.cgen.OwnVersion < 900;
        f_.exact_floats = front_.cvars.CompFlags.op_switch_used;
        f_.favour_size = ( front_.cvars.TargetSwitches & CGSW_X86_MSVC_SIZE ) != 0;
        f_.shortest = f_.favour_size && ( front_.cvars.GenSwitches & CGSW_GEN_SUPER_OPTIMAL ) != 0;      // (-oh)
        f_.gives_registers = f_.shortest;
        f_.traced = ( front_.cvars.GenSwitches & ( CGSW_GEN_DBG_NUMBERS | CGSW_GEN_DBG_LOCALS ) ) != 0;
        f_.routine = [this]( const char* id ) { return( routine( id ) ); };
        f_.number = [this]( double value, bool single ) { return( number( value, single ) ); };
        int at = 0, in_registers = 0;
        for( std::size_t k = 0; k < parameters.size(); ++k ) {
            const std::size_t i = f_.passing != nullptr && f_.passing->first_to_last ? parameters.size() - 1 - k : k;
            const auto [number, type] = parameters[i];
            whole::Local& l = f_.locals[static_cast<std::size_t>( number )];
            l.parameter = true;
            if( f_.passing != nullptr ) {
                l.parts = f_.passing->arguments[i];
                l.offset = at;
                if( l.parts.empty() || f_.passing->reserves ) at += ( l.size + 3 ) & ~3;
            } else if( convention.fastcall && in_registers < 2 && type != Type::Record && !whole::is_float( type ) && !whole::is_long( type ) )
                l.passed = static_cast<int>( in_registers++ == 0 ? r32::ECX : r32::EDX );
            else {
                l.offset = at;
                at += ( l.size + 3 ) & ~3;
            }
        }
        if( convention.callee_pops ) {
            f_.pops = at;
            f_.pops_pointer = true;
        }
    }

    // --- expressions ---
    Node* make( Op op, Type type, Node* a = nullptr, Node* b = nullptr ) { return( f_.make( op, type, a, b ) ); }
    Node* cast( Node* n, Type type )
    {
        if( type == Type::Void || type == Type::Record || n->type == type ) return( n );
        if( n->type == Type::Void ) return( make( Op::Comma, type, n, zero( type ) ) );      // (the value of nothing)
        if( n->type == Type::Record && n->op == Op::Load ) return( cast( n->a, type ) );
        return( make( Op::Cast, type, n ) );
    }
    Node* zero( Type type ) { return( make( whole::is_float( type ) ? Op::Number : Op::Constant, type ) ); }
    static TREEPTR only( TREEPTR t )
    {
        if( ( t->left != NULL ) == ( t->right != NULL ) ) throw NotTaken( "an operator with another number of parts" );
        return( t->left != NULL ? t->left : t->right );
    }
    Node* load( Node* address, TYPEPTR typ, bool is_volatile )
    {
        const Type type = type_of( typ );
        if( type == Type::Void ) return( address );
        Node* n = make( Op::Load, type, address );
        if( type == Type::Record ) n->size = size_of( typ );
        n->is_volatile = is_volatile;
        return( n );
    }
    // A record as one, whether the front end gives it or its address.
    Node* as_record( Node* n, TYPEPTR typ )
    {
        if( n->type == Type::Record ) return( n );
        Node* r = make( Op::Load, Type::Record, n );
        r->size = size_of( typ );
        return( r );
    }
    Node* address_of( Node* n ) { return( cast( n, Type::U32 ) ); }
    Node* lvalue( const OPNODE& op, Node* address )
    {
        near_only( op.flags );
        TYPEPTR typ = op.u2.result_type;
        if( is_field( typ ) ) {
            SkipTypedefs( typ );
            Node* field = make( Op::BitField, type_of_kind( CGenType( front_, typ ) ), address );
            field->start = typ->u.f.field_start;
            field->width = typ->u.f.field_type == TYP_BOOL ? 1 : static_cast<int>( typ->u.f.field_width );
            address = field;
        }
        if( ( op.flags & OPFLAG_RVALUE ) == 0 ) return( address );
        return( load( address, typ, ( op.flags & OPFLAG_VOLATILE ) != 0 ) );
    }
    Node* add_to_address( Node* address, Node* by )
    {
        address = address_of( address );
        by = cast( by, Type::U32 );
        const bool named = address->op == Op::LocalAddress || address->op == Op::GlobalAddress || address->op == Op::ThreadAddress;
        while( by->op == Op::Cast && by->a->op == Op::Constant ) by = f_.constant( Type::U32, by->a->value );
        if( named && by->op == Op::Constant ) {
            Node* n = make( address->op, Type::U32 );
            n->local = address->local;
            n->symbol = address->symbol;
            n->value = static_cast<std::int32_t>( address->value + by->value );
            return( n );
        }
        return( make( Op::Add, Type::U32, address, by ) );
    }
    Node* element_address( TREEPTR t )
    {
        Node* a = expr( t->left );
        Node* by = cast( expr( t->right ), Type::I32 );
        const int size = size_of( t->op.u2.result_type );
        if( size != 1 ) by = by->op == Op::Constant ? f_.constant( Type::I32, static_cast<std::int32_t>( by->value * size ) ) : make( Op::Mul, Type::I32, by, f_.constant( Type::I32, size ) );
        return( add_to_address( a, by ) );
    }
    Node* symbol_address( SYM_HANDLE handle, bool& is_volatile )
    {
        SYM_ENTRY sym;
        SymGet( front_, &sym, handle );
        is_volatile = ( sym.mods & FLAG_VOLATILE ) != 0;
        if( sym.mods & ( FLAG_FAR | FLAG_HUGE ) ) throw NotTaken( "a far variable" );
        const fe_attr attr = FEAttr( front_, static_cast<cg_sym_handle>( handle ) );
        const bool is_function = ( sym.flags & SYM_FUNCTION ) != 0;
        if( !is_function && ( sym.attribs.stg_class == SC_AUTO || sym.attribs.stg_class == SC_REGISTER || ( sym.flags & SYM_FUNC_RETURN_VAR ) || locals_.count( handle ) != 0 ) ) {
            Node* n = make( Op::LocalAddress, Type::U32 );
            n->local = local( handle, sym );
            return( n );
        }
        Node* n = make( !is_function && ( attr & FE_THREAD_DATA ) ? Op::ThreadAddress : Op::GlobalAddress, Type::U32 );
        n->symbol = symbol( handle );
        if( ( attr & FE_DLLIMPORT ) == 0 ) return( n );
        return( make( Op::Load, Type::U32, n ) );      // (the name is that of a pointer to it: __imp_...)
    }

    static std::optional<Op> binary_of( opr_code opr )
    {
        switch( opr ) {
        case OPR_ADD: case OPR_PLUS_EQUAL: case OPR_POSTINC: return( Op::Add );
        case OPR_SUB: case OPR_MINUS_EQUAL: case OPR_POSTDEC: return( Op::Sub );
        case OPR_MUL: case OPR_TIMES_EQUAL: return( Op::Mul );
        case OPR_DIV: case OPR_DIV_EQUAL: return( Op::Div );
        case OPR_MOD: case OPR_MOD_EQUAL: return( Op::Mod );
        case OPR_OR: case OPR_OR_EQUAL: return( Op::Or );
        case OPR_AND: case OPR_AND_EQUAL: return( Op::And );
        case OPR_XOR: case OPR_XOR_EQUAL: return( Op::Xor );
        case OPR_RSHIFT: case OPR_RSHIFT_EQUAL: return( Op::Shr );
        case OPR_LSHIFT: case OPR_LSHIFT_EQUAL: return( Op::Shl );
        default: return( std::nullopt );
        }
    }
    // The type two are worked out in together.
    static Type together( Type a, Type b )
    {
        if( a == Type::F64 || b == Type::F64 ) return( Type::F64 );
        if( a == Type::F32 || b == Type::F32 ) return( Type::F32 );
        if( a == Type::U64 || b == Type::U64 ) return( Type::U64 );
        if( a == Type::I64 || b == Type::I64 ) return( Type::I64 );
        return( a == Type::U32 || b == Type::U32 ? Type::U32 : Type::I32 );
    }
    static bool works_on_low_bits( Op op ) { return( op == Op::Add || op == Op::Sub || op == Op::And || op == Op::Or || op == Op::Xor || op == Op::Shl ); }
    Node* update( const OPNODE& op, Op binary, Node* address, Node* by, bool old_value )
    {
        const Type type = is_field( op.u2.result_type ) ? type_of_kind( CGenType( front_, op.u2.result_type ) ) : type_of( op.u2.result_type );
        const bool shifts = binary == Op::Shl || binary == Op::Shr;
        const bool whole_numbers = !whole::is_float( type ) && !whole::is_float( by->type );
        Type wide = shifts ? together( type, Type::I32 ) : together( type, by->type );
        const bool in_its_type = whole_numbers && whole::size_of( type ) <= 4 && ( works_on_low_bits( binary ) || binary == Op::Shr );
        if( in_its_type ) wide = type;
        Node* n = make( Op::Update, type, address_or_field( address ), shifts ? cast( by, Type::U32 ) : in_its_type ? cast( by, type ) : by );
        n->binary = binary;
        n->wide = wide;
        n->old_value = old_value;
        n->is_volatile = ( op.flags & OPFLAG_VOLATILE ) != 0;
        return( n );
    }
    Node* address_or_field( Node* n ) { return( n->op == Op::BitField ? n : address_of( n ) ); }

    Node* number_node( const OPNODE& op )
    {
        const auto v = static_cast<std::int32_t>( op.u2.ulong_value );
        switch( op.u1.const_type ) {
        case TYP_BOOL: case TYP_UCHAR: return( f_.constant( Type::U8, static_cast<std::uint8_t>( v ) ) );
        case TYP_CHAR: return( f_.constant( Type::I8, static_cast<std::int8_t>( v ) ) );
        case TYP_SHORT: return( f_.constant( Type::I16, static_cast<std::int16_t>( v ) ) );
        case TYP_USHORT: case TYP_WCHAR: return( f_.constant( Type::U16, static_cast<std::uint16_t>( v ) ) );
        case TYP_INT: case TYP_LONG: case TYP_ENUM: return( f_.constant( Type::I32, v ) );
        case TYP_UINT: case TYP_ULONG: return( f_.constant( Type::U32, v ) );
        case TYP_POINTER: near_only( op.flags ); return( f_.constant( Type::U32, v ) );
        case TYP_LONG64: case TYP_ULONG64: {
            std::int64_t eight;
            static_assert( sizeof( op.u2.ulong64_value ) == sizeof( eight ) );
            std::memcpy( &eight, &op.u2.ulong64_value, sizeof( eight ) );
            return( f_.constant( op.u1.const_type == TYP_LONG64 ? Type::I64 : Type::U64, eight ) );
        }
        default: throw NotTaken( "a number of another kind" );
        }
    }
    Node* float_node( const OPNODE& op )
    {
        const FLOATVAL* flt = op.u2.float_value;
        if( op.u1.const_type != TYP_FLOAT && op.u1.const_type != TYP_DOUBLE && op.u1.const_type != TYP_LONG_DOUBLE ) throw NotTaken( "an imaginary number" );
        Node* n = make( Op::Number, op.u1.const_type == TYP_FLOAT ? Type::F32 : Type::F64 );
        n->number = flt->len != 0 ? std::strtod( flt->string, nullptr ) : flt->ld.u.value;
        return( n );
    }
    Node* helper_call( const char* id, Type type )
    {
        Node* n = make( Op::Call, type, make( Op::GlobalAddress, Type::U32 ) );
        n->a->symbol = routine( id );
        return( n );
    }
    static whole::Math math_of( unsigned char of )
    {
        using whole::Math;
        switch( of ) {
        case O_LOG: return( Math::Log );
        case O_COS: return( Math::Cos );
        case O_SIN: return( Math::Sin );
        case O_TAN: return( Math::Tan );
        case O_SQRT: return( Math::Sqrt );
        case O_FABS: return( Math::Fabs );
        case O_POW: return( Math::Pow );
        case O_ATAN2: return( Math::Atan2 );
        case O_FMOD: return( Math::Fmod );
        case O_ACOS: return( Math::Acos );
        case O_ASIN: return( Math::Asin );
        case O_ATAN: return( Math::Atan );
        case O_COSH: return( Math::Cosh );
        case O_EXP: return( Math::Exp );
        case O_LOG10: return( Math::Log10 );
        case O_SINH: return( Math::Sinh );
        case O_TANH: return( Math::Tanh );
        default: throw NotTaken( "a function of numbers of another kind" );
        }
    }

    Node* expr( TREEPTR t )
    {
        const OPNODE& op = t->op;
        switch( op.opr ) {
        case OPR_PUSHINT: return( number_node( op ) );
        case OPR_PUSHFLOAT: return( float_node( op ) );
        case OPR_PUSHSYM: {
            SYM_ENTRY sym;
            SymGet( front_, &sym, op.u2.sym_handle );
            bool is_volatile = false;
            Node* address = symbol_address( op.u2.sym_handle, is_volatile );
            if( sym.flags & SYM_FUNCTION ) return( address );
            return( load( address, sym.sym_type, is_volatile || ( op.flags & OPFLAG_VOLATILE ) ) );
        }
        case OPR_PUSHADDR: {
            bool is_volatile = false;
            return( symbol_address( op.u2.sym_handle, is_volatile ) );
        }
        case OPR_PUSHSTRING: {
            const STR_HANDLE text = op.u2.string_handle;
            if( text->flags & STRLIT_FAR ) throw NotTaken( "a far string" );
            Emit1String( front_, text );
            Node* n = make( Op::GlobalAddress, Type::U32 );
            n->symbol = text_name( text->back_handle, StringSegment( front_, text ) );
            return( n );
        }
        case OPR_NEG: case OPR_COM: {
            const Type type = type_of( op.u2.result_type );
            return( make( op.opr == OPR_NEG ? Op::Negate : Op::Complement, type, cast( expr( only( t ) ), type ) ) );
        }
        case OPR_NOT: return( make( Op::Not, Type::I32, expr( only( t ) ) ) );
        case OPR_ADDROF: case OPR_NOP: return( expr( only( t ) ) );
        case OPR_ADD: case OPR_SUB: case OPR_MUL: case OPR_DIV: case OPR_MOD: case OPR_OR: case OPR_AND: case OPR_XOR: case OPR_RSHIFT: case OPR_LSHIFT: {
            const Type type = is_record( op.u2.result_type ) ? Type::U32 : type_of( op.u2.result_type );
            const Op binary = *binary_of( op.opr );
            const bool shifts = binary == Op::Shl || binary == Op::Shr;
            Node* a = expr( t->left );
            Node* b = expr( t->right );
            if( type == Type::U32 && binary == Op::Add ) return( add_to_address( a, b ) );
            return( make( binary, type, cast( a, type ), cast( b, shifts ? Type::U32 : type ) ) );
        }
        case OPR_CMP: {
            const Type type = type_of( op.u2.compare_type );
            Node* a = cast( expr( t->left ), type );
            Node* n = make( Op::Compare, Type::I32, a, cast( expr( t->right ), type ) );
            using cb::build::codegen16::Relation;
            switch( op.u1.cc ) {
            case CC_EQ: n->relation = Relation::Equal; break;
            case CC_NE: n->relation = Relation::NotEqual; break;
            case CC_LT: n->relation = Relation::Less; break;
            case CC_LE: n->relation = Relation::LessEqual; break;
            case CC_GT: n->relation = Relation::Greater; break;
            case CC_GE: n->relation = Relation::GreaterEqual; break;
            default: throw NotTaken( "a comparison of another kind" );
            }
            return( n );
        }
        case OPR_OR_OR: case OPR_AND_AND: {
            Node* a = expr( t->left );
            return( make( op.opr == OPR_OR_OR ? Op::OrOr : Op::AndAnd, Type::I32, a, expr( t->right ) ) );
        }
        case OPR_QUESTION: {
            if( t->right == NULL || t->right->op.opr != OPR_COLON ) throw NotTaken( "a choice of another form" );
            Node* n = make( Op::Choose, type_of( op.u2.result_type ), expr( t->left ) );
            n->b = of_type( expr( t->right->left ), op.u2.result_type );
            n->c = of_type( expr( t->right->right ), op.u2.result_type );
            return( value_or_address( op, n ) );
        }
        case OPR_COMMA: {
            const Type type = type_of( op.u2.result_type );
            Node* a = expr( t->left );
            Node* b = of_type( expr( t->right ), op.u2.result_type );
            return( value_or_address( op, make( Op::Comma, type == Type::Void ? b->type : type, a, b ) ) );
        }
        case OPR_EQUALS: {
            const bool field = is_field( op.u2.result_type );
            const Type type = field ? type_of_kind( CGenType( front_, op.u2.result_type ) ) : type_of( op.u2.result_type );
            Node* a = address_or_field( expr( t->left ) );
            Node* n = make( Op::Assign, type, a, of_type( expr( t->right ), op.u2.result_type ) );
            n->is_volatile = ( op.flags & OPFLAG_VOLATILE ) != 0;
            return( value_or_address( op, n ) );
        }
        case OPR_OR_EQUAL: case OPR_AND_EQUAL: case OPR_XOR_EQUAL: case OPR_RSHIFT_EQUAL: case OPR_LSHIFT_EQUAL: case OPR_PLUS_EQUAL: case OPR_MINUS_EQUAL:
        case OPR_TIMES_EQUAL: case OPR_DIV_EQUAL: case OPR_MOD_EQUAL: case OPR_POSTINC: case OPR_POSTDEC: {
            Node* a = expr( t->left );
            Node* b = expr( t->right );
            return( update( op, *binary_of( op.opr ), a, b, op.opr == OPR_POSTINC || op.opr == OPR_POSTDEC ) );
        }
        case OPR_POINTS: {
            near_only( op.flags );
            Node* a = address_of( expr( only( t ) ) );
            TYPEPTR typ = op.u2.result_type;
            SkipTypedefs( typ );
            if( ( op.flags & OPFLAG_RVALUE ) == 0 || typ->object == NULL ) return( a );
            return( load( a, typ->object, ( op.flags & OPFLAG_VOLATILE ) != 0 ) );
        }
        case OPR_DOT: case OPR_ARROW: {
            Node* a = expr( t->left );
            return( lvalue( op, add_to_address( a, expr( t->right ) ) ) );
        }
        case OPR_INDEX: return( lvalue( op, element_address( t ) ) );
        case OPR_CONVERT: {
            Node* a = expr( only( t ) );
            TYPEPTR typ = op.u2.result_type;
            SkipTypedefs( typ );
            return( typ->decl_type == TYP_VOID ? a : of_type( a, typ ) );
        }
        case OPR_MATHFUNC: case OPR_MATHFUNC2: {
            Node* n = make( Op::Math, Type::F64 );
            n->math = math_of( op.u1.mathfunc );
            if( op.opr == OPR_MATHFUNC ) n->a = cast( expr( only( t ) ), Type::F64 );
            else {
                n->a = cast( expr( t->left ), Type::F64 );
                n->b = cast( expr( t->right ), Type::F64 );
            }
            return( n );
        }
        case OPR_EXCEPT_CODE: {
            if( handlers_.empty() ) throw NotTaken( "an exception's code outside its handler" );
            Node* n = make( Op::ExceptionCode, Type::I32 );
            n->value = handlers_.back().scope;
            return( n );
        }
        case OPR_EXCEPT_INFO: return( make( Op::ExceptionInfo, Type::U32 ) );
        case OPR_ABNORMAL_TERMINATION: return( helper_call( "_abnormal_termination", Type::I32 ) );
        case OPR_CALL: return( call( t ) );
        default: throw NotTaken( "operator " + std::to_string( static_cast<int>( op.opr ) ) );
        }
    }
    Node* of_type( Node* n, TYPEPTR typ )
    {
        if( is_field( typ ) ) return( cast( n, type_of_kind( CGenType( front_, typ ) ) ) );
        return( is_record( typ ) ? as_record( n, typ ) : cast( n, type_of( typ ) ) );
    }
    // A record that is chosen, assigned or returned: itself where the front end takes its value, else its address.
    Node* value_or_address( const OPNODE& op, Node* n )
    {
        if( n->type != Type::Record ) return( n );
        n->size = size_of( op.u2.result_type );
        return( ( op.flags & OPFLAG_RVALUE ) ? n : make( Op::Cast, Type::U32, n ) );
    }

    TYPEPTR function_type( SYM_HANDLE called )
    {
        TYPEPTR typ = SymGetPtr( front_, called )->sym_type;
        SkipTypedefs( typ );
        if( typ->decl_type == TYP_POINTER ) {
            typ = typ->object;
            SkipTypedefs( typ );
        }
        return( typ->decl_type == TYP_FUNCTION ? typ : NULL );
    }
    static bool takes_more( TYPEPTR function )
    {
        if( function == NULL || function->u.fn.parms == NULL ) return( false );
        for( const TYPEPTR* parm = function->u.fn.parms; *parm != NULL; ++parm )
            if( ( *parm )->decl_type == TYP_DOT_DOT_DOT ) return( true );
        return( false );
    }
    // C's promotion where no parameter as narrow is declared: without a prototype and after `...`; an enum is an int to Microsoft C.
    void widen( std::vector<Node*>& arguments, TYPEPTR function, bool old_style )
    {
        const TYPEPTR* parm = function != NULL ? function->u.fn.parms : NULL;
        for( Node*& a : arguments ) {
            TYPEPTR to = NULL;
            if( parm != NULL && *parm != NULL && ( *parm )->decl_type != TYP_DOT_DOT_DOT ) {
                to = *parm++;
                SkipTypedefs( to );
            }
            const bool narrow = !whole::is_float( a->type ) && a->type != Type::Record && whole::size_of( a->type ) < 4;
            if( to == NULL ) a = narrow ? cast( a, Type::I32 ) : a->type == Type::F32 ? cast( a, Type::F64 ) : a;
            else if( narrow && ( to->decl_type == TYP_ENUM || old_style ) ) a = cast( a, Type::I32 );
            else if( to->decl_type != TYP_VOID && a->type != Type::Record && !is_record( to ) ) {
                const Type type = type_of( to );
                if( whole::size_of( type ) > whole::size_of( a->type ) ) a = cast( a, type );
            }
        }
    }

    Node* call( TREEPTR t )
    {
        const TREEPTR chain = t->left;
        if( chain == NULL || ( chain->op.opr != OPR_FUNCNAME && chain->op.opr != OPR_CALL_INDIRECT ) ) throw NotTaken( "a call of another form" );
        const SYM_HANDLE called = chain->op.u2.sym_handle;
        const TYPEPTR prototype = function_type( called );
        TYPEPTR result_type = prototype != NULL ? prototype->object : t->op.u2.result_type;
        Node* n = make( Op::Call, type_of( result_type ) );
        for( TREEPTR parm = t->right; parm != NULL; parm = parm->left ) {
            if( parm->op.opr != OPR_PARM ) throw NotTaken( "a call of another form" );
            n->arguments.push_back( of_type( expr( parm->right ), parm->op.u2.result_type ) );
        }
        SYM_ENTRY callee;
        const aux_info* inf = FindInfo( front_, &callee, called );
        widen( n->arguments, prototype, ( callee.flags & SYM_OLD_STYLE_FUNC ) != 0 );
        const char* id = callee.name;
        if( id != NULL && std::strstr( id, "setjmp" ) != NULL ) f_.returns_twice = true;
        if( chain->op.opr == OPR_FUNCNAME && id != NULL && ( std::strcmp( id, "_alloca" ) == 0 || std::strcmp( id, "alloca" ) == 0 ) && n->arguments.size() == 1 )
            return( make( Op::Alloca, Type::U32, cast( n->arguments[0], Type::U32 ) ) );
        std::vector<Type> given;
        for( const Node* a : n->arguments ) given.push_back( a->type );
        const int result_size = n->type == Type::Record ? size_of( result_type ) : 0;
        bool by_place = false;
        if( inf->code != NULL ) {
            n->op = Op::InPlace;
            n->code = &in_place( *inf );
            if( id == NULL || std::strncmp( id, "F.", 2 ) != 0 ) n->passing =        // (not __asm: what it leaves on the stack is for the next one)
                &passing_of( *inf, inf->cclass, inf->cclass_target, true, given, n->type, result_size, by_place );
        } else {
            const bool more = takes_more( prototype );
            const Convention convention = convention_of( called, given, more, n->type, result_size );
            n->passing = convention.passing;
            by_place = convention.by_place;
            n->callee_pops = convention.callee_pops && !more;
            n->fastcall = convention.fastcall && !more;
            if( chain->op.opr == OPR_CALL_INDIRECT ) n->a = address_of( expr( only( chain ) ) );
            else {
                bool is_volatile = false;
                n->a = symbol_address( called, is_volatile );
            }
        }
        if( by_place ) n->value = 1;
        if( by_place && n->type != Type::Record ) {      // (a float where the caller says)
            const Type type = std::exchange( n->type, Type::Record );
            n->size = whole::size_of( type );
            return( make( Op::Load, type, make( Op::Cast, Type::U32, n ) ) );
        }
        if( n->type != Type::Record ) return( n );
        n->size = result_size;
        OPNODE op = t->op;
        op.u2.result_type = result_type;
        return( value_or_address( op, n ) );
    }

    // --- machine code in the C ---
    const whole::InPlaceCode& in_place( const aux_info& inf )
    {
        whole::InPlaceCode& c = codes_.emplace_back();
        const byte_seq& code = *inf.code;
        for( byte_seq_len i = 0; i < code.length; ) {
            const byte b = code.data[i++];
            if( !code.relocs || b != FLOATING_FIXUP_BYTE ) {
                c.bytes.push_back( b );
                continue;
            }
            const byte kind = code.data[i++];
            if( kind == FLOATING_FIXUP_BYTE ) {
                c.bytes.push_back( kind );
                continue;
            }
            if( kind == FIX_OWN_JUMP || kind == FIX_OWN_LABEL ) {
                unsigned label = 0;
                std::memcpy( &label, code.data + i, sizeof( label ) );
                i += sizeof( label );
                if( kind == FIX_OWN_LABEL ) c.labels.push_back( { c.bytes.size(), static_cast<int>( label ) } );
                else {
                    whole::InPlaceCode::Patch& p = c.patches.emplace_back();
                    p.at = c.bytes.size();
                    p.label = static_cast<int>( label );
                    c.bytes.insert( c.bytes.end(), 4, 0 );
                }
                continue;
            }
            if( kind != FIX_SYM_OFFSET && kind != FIX_SYM_RELOFF ) {
                if( kind != FIX_SYM_SEGMENT ) continue;      // (of the emulator of a coprocessor)
            }
            BYTE_SEQ_SYM of = nullptr;
            BYTE_SEQ_OFF plus = 0;
            std::memcpy( &of, code.data + i, sizeof( of ) );
            i += sizeof( of );
            std::memcpy( &plus, code.data + i, sizeof( plus ) );
            i += sizeof( plus );
            whole::InPlaceCode::Patch& p = c.patches.emplace_back();
            p.at = c.bytes.size();
            p.relative = kind == FIX_SYM_RELOFF;
            p.plus = static_cast<std::int32_t>( plus );
            p.section = kind == FIX_SYM_SEGMENT;
            const SYM_HANDLE handle = static_cast<SYM_HANDLE>( of );
            SYM_ENTRY sym;
            SymGet( front_, &sym, handle );
            const bool in_frame = ( sym.flags & SYM_FUNCTION ) == 0 && ( sym.attribs.stg_class == SC_AUTO || sym.attribs.stg_class == SC_REGISTER || locals_.count( handle ) != 0 );
            if( in_frame ) p.local = local( handle, sym );
            else p.symbol = symbol( handle );
            c.bytes.insert( c.bytes.end(), p.section ? 2 : 4, 0 );
        }
        c.caller_pops = ( inf.cclass & FECALL_GEN_CALLER_POPS ) != 0;
        return( c );
    }

    // --- statements ---
    Step& step( Step::Kind kind, int label = -1, Node* value = nullptr )
    {
        Step& s = f_.body.emplace_back();
        s.kind = kind;
        s.label = label;
        s.value = value;
        return( s );
    }
    // A goto out of a __try leaves it: its __finally blocks are done first. (The front end says so for break, continue and return only.)
    void unwind_jumps()
    {
        std::map<int, int> scope_of;
        int now = -1;
        for( const Step& s : f_.body ) {
            if( s.kind == Step::Kind::SetScope ) now = s.label;
            else if( s.kind == Step::Kind::Label ) scope_of[s.label] = now;
        }
        std::vector<Step> body;
        const auto add = [&]( Step::Kind kind, int label ) {
            Step s;
            s.kind = kind;
            s.label = label;
            body.push_back( s );
        };
        now = -1;
        for( Step& s : f_.body ) {
            if( s.kind == Step::Kind::SetScope ) now = s.label;
            const bool jumps = s.kind == Step::Kind::Jump || s.kind == Step::Kind::Branch;
            const bool unwound = !body.empty() && body.back().kind == Step::Kind::Unwind;
            const auto to = jumps && !unwound ? scope_of.find( s.label ) : scope_of.end();
            if( to == scope_of.end() || to->second == now ) {
                body.push_back( std::move( s ) );
                continue;
            }
            const int target = s.label, past = f_.labels++;
            const bool conditional = s.kind == Step::Kind::Branch;
            if( conditional ) {
                s.when = !s.when;
                s.label = past;
                body.push_back( std::move( s ) );
            }
            add( Step::Kind::Unwind, to->second );
            add( Step::Kind::Jump, target );
            if( conditional ) add( Step::Kind::Label, past );
        }
        f_.body = std::move( body );
    }
    whole::Scope& scope( int n )
    {
        if( f_.scopes.size() <= static_cast<std::size_t>( n ) ) f_.scopes.resize( static_cast<std::size_t>( n ) + 1 );
        return( f_.scopes[static_cast<std::size_t>( n )] );
    }

    // One statement; true for the function's end.
    bool statement( TREEPTR& tree )
    {
        const TREEPTR t = tree->right;
        const OPNODE& op = t->op;
        switch( op.opr ) {
        case OPR_LABELCOUNT: f_.labels = static_cast<int>( op.u2.label_count ) + 1; break;
        case OPR_NEWBLOCK: case OPR_ENDBLOCK: case OPR_NOP: break;
        case OPR_LABEL:
            step( Step::Kind::Label, op.u2.label_index );
            while( !handlers_.empty() && handlers_.back().end == op.u2.label_index ) handlers_.pop_back();
            break;
        case OPR_CASE: if( op.u2.case_info->gen_label ) step( Step::Kind::Label, op.u2.case_info->label ); break;
        case OPR_JUMP: step( Step::Kind::Jump, last_jump_ = op.u2.label_index ); break;
        case OPR_JUMPTRUE: step( Step::Kind::Branch, op.u2.label_index, expr( only( t ) ) ).when = true; break;
        case OPR_JUMPFALSE: step( Step::Kind::Branch, op.u2.label_index, expr( only( t ) ) ).when = false; break;
        case OPR_RETURN: {
            TYPEPTR typ = SymGetPtr( front_, function_ )->sym_type;
            SkipTypedefs( typ );
            Node* value = expr( only( t ) );
            value = f_.result == Type::Void ? value : of_type( value, typ->object );
            if( float_result_ != Type::Void ) {
                whole::Local l;
                l.size = f_.result_size;
                f_.locals.push_back( l );
                Node* at[2];
                for( Node*& a : at ) {
                    a = make( Op::LocalAddress, Type::U32 );
                    a->local = static_cast<int>( f_.locals.size() ) - 1;
                }
                Node* record = make( Op::Load, Type::Record, at[1] );
                record->size = f_.result_size;
                value = make( Op::Comma, Type::Record, make( Op::Assign, float_result_, at[0], value ), record );
            }
            Step& s = step( Step::Kind::Return, -1, value );
            const TREEPTR next = tree->left;
            if( next != NULL && next->right != NULL && next->right->op.opr == OPR_UNWIND ) {
                s.unwinds = true;
                tree = next;
            }
            break;
        }
        case OPR_SWITCH: {
            Node* value = expr( only( t ) );
            if( whole::size_of( value->type ) < 4 ) value = cast( value, Type::I32 );
            Step& s = step( Step::Kind::Switch, -1, value );
            const SWITCHPTR info = op.u2.switch_info;
            if( info->default_label != 0 ) s.label = info->default_label;
            for( CASEPTR c = info->case_list; c != NULL; c = c->next_case ) {
                std::int64_t v;
                std::memcpy( &v, &c->value, sizeof( v ) );
                s.cases.push_back( { v, c->label } );
            }
            break;
        }
        case OPR_TRY: {
            const int parent = op.u2.st.parent_scope;
            ended_ = op.u2.st.u.try_index;
            before_ended_ = parent;
            step( Step::Kind::SetScope, parent );
            if( parent >= 0 ) scope( parent );
            break;
        }
        case OPR_UNWIND: step( Step::Kind::Unwind, op.u2.st.u.try_index ); break;
        case OPR_EXCEPT:
            scope( ended_ ).parent = before_ended_;
            handlers_.push_back( { ended_, last_jump_ } );
            step( Step::Kind::Filter, ended_ );
            break;
        case OPR_FINALLY:
            scope( ended_ ).parent = before_ended_;
            scope( ended_ ).is_finally = true;
            step( Step::Kind::Finally, ended_ );
            break;
        case OPR_END_FINALLY: step( Step::Kind::EndFinally ); break;
        case OPR_FUNCEND: return( true );
        case OPR_STMT: case OPR_FUNCTION: throw NotTaken( "a statement of another kind" );
        case OPR_CALL:
            if( t->left != NULL && t->left->op.opr == OPR_FUNCNAME && t->left->op.u2.sym_handle == front_.cvars.SymExcept ) {
                if( handlers_.empty() || t->right == NULL ) throw NotTaken( "a filter of another form" );
                step( Step::Kind::FilterEnd, handlers_.back().scope, cast( expr( t->right->right ), Type::I32 ) );
                break;
            }
            [[fallthrough]];
        default: step( Step::Kind::Evaluate, -1, expr( t ) ); break;
        }
        return( false );
    }

    struct Handler {
        int scope = 0;
        int end = -1;      // the label behind it
    };

    FrontRun& front_;
    SYM_HANDLE function_;
    whole::Function f_;
    std::map<SYM_HANDLE, int> locals_;
    std::map<std::string, SymbolId> numbers_;
    std::vector<ObjectName> names_;
    std::deque<whole::InPlaceCode> codes_;
    std::deque<whole::Passing> passings_;
    Type float_result_ = Type::Void;      // of a function that puts it where the caller says
    std::vector<Handler> handlers_;
    int first_line_ = 0, last_line_ = 0;
    int ended_ = -1, before_ended_ = -1, last_jump_ = -1;
};

}  // namespace

TREEPTR generate_whole_code( FrontRun& front, SYM_HANDLE function, TREEPTR tree )
{
    return( Adapter( front, function ).run( tree ) );
}

// What _MSC_VER says; 900 when it is not defined.
int microsoft_version( FrontRun& front )
{
    const MEPTR m = MacroLookup( front, "_MSC_VER" );
    if( m == NULL || m->macro_defn == 0 ) return( 900 );
    const std::string body( reinterpret_cast<const char*>( m ) + m->macro_defn, m->macro_len > m->macro_defn ? m->macro_len - m->macro_defn : 0 );
    for( std::size_t i = 0; i < body.size(); ++i ) {
        std::size_t n = i;
        while( n < body.size() && body[n] >= '0' && body[n] <= '9' ) ++n;
        if( n - i >= 3 ) return( std::atoi( body.substr( i, n - i ).c_str() ) );
    }
    return( 900 );
}
