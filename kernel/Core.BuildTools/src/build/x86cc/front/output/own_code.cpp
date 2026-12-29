// The syntax tree of a function given to CodeBreaker's own 16-bit code generator (build/codegen16).
#include "cvars.h"
#include "cg.h"
#include "cgdefs.h"
#include "cgswitch.h"
#include "cgprotos.h"
#include "feprotos.h"
#include "cgen.h"
#include "cfeinfo.h"
#include "frontrun.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "own_code.h"
#include "build/codegen16/names.hpp"

namespace own = cb::build::codegen16;
using own::Node;
using own::Op;
using own::Type;

namespace {

// Thrown for what the tree has and the generator is not told of: the function goes to the other one.
class NotTaken : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// _fastcall as it is predefined; registers a #pragma aux names are not Microsoft's.
bool is_fastcall( FrontRun& front, SYM_HANDLE handle )
{
    SYM_ENTRY sym;
    const aux_info* inf = FindInfo( front, &sym, handle );
    return( inf == &FastcallInfo( front ) && inf->parms == front.callinfo_file.FastcallParms );
}

// Microsoft C 8's _fastcall: each argument, from the first, takes the first of its registers that is still free, a pointer's being
// BX before the others. 4 bytes that are no far pointer are in DX:AX. What gets none is on the stack.
class Fastcall {
public:
    std::int8_t take( Type type, bool pointer )
    {
        static constexpr std::int8_t kAX = 0, kDX = 2, kBX = 3;   // (codegen16/machine.hpp)
        const auto is_free = [&]( std::int8_t r ) { return( ( used_ & ( 1u << r ) ) == 0 ); };
        const auto use = [&]( std::int8_t r ) { used_ |= 1u << r; return( r ); };
        if( own::size_of( type ) == 4 ) {
            if( type == Type::Far || !is_free( kAX ) || !is_free( kDX ) ) return( -1 );
            use( kDX );
            return( use( kAX ) );
        }
        for( const std::int8_t r : { pointer ? kBX : kAX, pointer ? kAX : kDX, pointer ? kDX : kBX } )
            if( is_free( r ) ) return( use( r ) );
        return( -1 );
    }

private:
    unsigned used_ = 0;
};

// The registers a #pragma aux names for the arguments, as the front end's own generator gives them out: each argument takes the next of
// them that is large enough for it, and after one that finds none all are on the stack.
class NamedRegisters {
public:
    explicit NamedRegisters( const hw_reg_set* list )
    {
        for( ; !HW_CEqual( *list, HW_EMPTY ); ++list ) {
            if( HW_CEqual( *list, HW_AX ) ) free_.push_back( { 0, 2 } );   // (codegen16/machine.hpp)
            else if( HW_CEqual( *list, HW_CX ) ) free_.push_back( { 1, 2 } );
            else if( HW_CEqual( *list, HW_DX ) ) free_.push_back( { 2, 2 } );
            else if( HW_CEqual( *list, HW_BX ) ) free_.push_back( { 3, 2 } );
            else if( HW_CEqual( *list, HW_DX_AX ) ) free_.push_back( { 0, 4 } );
            else throw NotTaken( "arguments in other registers" );
        }
        std::ranges::reverse( free_ );
    }
    std::int8_t take( Type type )
    {
        const int size = own::size_of( type );
        while( !free_.empty() && free_.back().size < size ) free_.pop_back();
        if( free_.empty() ) return( -1 );
        const Place place = free_.back();
        if( size <= 2 && place.size == 4 ) throw NotTaken( "a word in one of two registers" );
        free_.pop_back();
        return( place.low );
    }

private:
    struct Place {
        std::int8_t low;    // (of 4 bytes, the high half is in DX)
        int size;
    };
    std::vector<Place> free_;     // (the last one is the next)
};

class Adapter {
public:
    Adapter( FrontRun& front, SYM_HANDLE function ) : front_( front ), function_( function ) {}

    TREEPTR run( TREEPTR tree )
    {
        about_the_function();
        for( tree = tree->left; tree != NULL; tree = tree->left ) {
            if( statement( tree ) ) {
                break;
            }
        }
        if( tree == NULL ) throw NotTaken( "no end" );
        own::Result made = own::generate( f_ );
        if( !made.made ) throw NotTaken( made.why );
        write_own_code( *front_.back, function_, made.code, names_ );
        return( tree );
    }

private:
    static constexpr std::int32_t kCS = 9, kSS = 10, kDS = 11;   // (codegen16/machine.hpp)

    bool big_code() const { return( (front_.cvars.TargetSwitches & CGSW_X86_BIG_CODE) != 0 ); }
    bool big_data() const { return( (front_.cvars.TargetSwitches & CGSW_X86_BIG_DATA) != 0 ); }

    // --- types ---
    Type type_of_kind( cg_type t ) const
    {
        switch( t ) {
        case TY_INT_1: return( Type::I8 );
        case TY_UINT_1: return( Type::U8 );
        case TY_INT_2: case TY_INTEGER: return( Type::I16 );
        case TY_UINT_2: case TY_UNSIGNED: case TY_NEAR_POINTER: case TY_NEAR_CODE_PTR: return( Type::U16 );
        case TY_INT_4: return( Type::I32 );
        case TY_UINT_4: return( Type::U32 );
        case TY_LONG_POINTER: case TY_LONG_CODE_PTR: return( Type::Far );
        case TY_POINTER: return( big_data() ? Type::Far : Type::U16 );
        case TY_CODE_PTR: return( big_code() ? Type::Far : Type::U16 );
        default: throw NotTaken( "a type of its own" );
        }
    }
    Type type_of( TYPEPTR typ )
    {
        SkipTypedefs( typ );
        switch( typ->decl_type ) {
        case TYP_VOID: return( Type::Void );
        case TYP_STRUCT: case TYP_UNION: case TYP_ARRAY: case TYP_FCOMPLEX: case TYP_DCOMPLEX: case TYP_LDCOMPLEX: throw NotTaken( "a record as a value" );
        case TYP_FIELD: case TYP_UFIELD: throw NotTaken( "a bit field" );
        case TYP_FUNCTION: throw NotTaken( "a function as a value" );
        case TYP_POINTER:
            if( typ->u.p.decl_flags & FLAG_BASED ) throw NotTaken( "a based pointer" );   // (is_place_in_segment: one that is no variable's value)
            break;
        default: break;
        }
        return( type_of_kind( CGenType( front_, typ ) ) );
    }
    // The address of something in a segment that is named, or that plus a number: far here.
    static bool is_place_in_segment( TYPEPTR typ )
    {
        SkipTypedefs( typ );
        return( typ->decl_type == TYP_POINTER && ( typ->u.p.decl_flags & FLAG_BASED ) != 0 && ( typ->u.p.based_kind == BASED_SEGNAME || typ->u.p.based_kind == BASED_NONE ) );
    }
    Type pointer_type( op_flags flags ) const
    {
        if( Far16Pointer( flags ) ) throw NotTaken( "a 32-bit pointer" );
        if( flags & OPFLAG_HUGEPTR ) throw NotTaken( "a huge pointer" );
        if( flags & OPFLAG_FARPTR ) return( Type::Far );
        if( flags & OPFLAG_NEARPTR ) return( Type::U16 );
        return( big_data() ? Type::Far : Type::U16 );
    }

    // --- names ---
    own::SymbolId name( const own::ObjectName& n )
    {
        for( std::size_t i = 0; i < names_.size(); ++i )
            if( names_[i].kind == n.kind && names_[i].symbol == n.symbol && names_[i].label == n.label ) return( static_cast<own::SymbolId>( i + 1 ) );
        names_.push_back( n );
        return( static_cast<own::SymbolId>( names_.size() ) );
    }
    // (the front end numbers what is declared)
    static int declared( SYM_HANDLE handle ) { return( static_cast<int>( reinterpret_cast<pointer_uint>( handle ) ) ); }
    own::SymbolId symbol( SYM_HANDLE handle )
    {
        const own::SymbolId id = name( { own::ObjectName::Kind::Symbol, handle, nullptr, 0 } );
        f_.declared.resize( names_.size() );
        f_.declared[id - 1] = declared( handle );
        return( id );
    }

    // A routine of Microsoft C's library, by the name it has in C.
    own::SymbolId library_routine( const char* wanted )
    {
        for( auto h = static_cast<pointer_uint>( front_.csym.NextSymHandle ); h > 0; --h ) {
            const auto handle = reinterpret_cast<SYM_HANDLE>( h );
            const SYMPTR sym = SymGetPtr( front_, handle );
            if( sym->name != NULL && sym->level == 0 && std::strcmp( sym->name, wanted ) == 0 ) return( symbol( handle ) );
        }
        return( symbol( MakeFunction( front_, wanted, GetType( front_, TYP_VOID ) ) ) );
    }

    static bool is_automatic( const SYM_ENTRY& sym ) { return( sym.attribs.stg_class == SC_AUTO || sym.attribs.stg_class == SC_REGISTER ); }

    int local( SYM_HANDLE handle, const SYM_ENTRY& sym )
    {
        const auto known = locals_.find( handle );
        if( known != locals_.end() ) return( known->second );
        own::Local l;
        l.block = block_;
        l.declared = declared( handle );
        TYPEPTR typ = sym.sym_type;
        SkipTypedefs( typ );
        l.size = static_cast<int>( SizeOfArg( front_, typ ) );   // (TypeSize gives how many elements an array has)
        l.wants_register = sym.attribs.stg_class == SC_REGISTER;
        l.is_volatile = ( sym.mods & FLAG_VOLATILE ) != 0 || ( sym.flags & ( SYM_USED_IN_PRAGMA | SYM_TRY_VOLATILE ) ) != 0;
        l.type = l.size == 1 ? Type::U8 : l.size == 2 ? Type::U16 : Type::Void;
        if( typ->decl_type == TYP_POINTER && l.size == 4 && type_of( typ ) == Type::Far ) l.type = Type::Far;
        l.is_record = typ->decl_type == TYP_STRUCT || typ->decl_type == TYP_UNION || typ->decl_type == TYP_ARRAY || l.size > 4;
        if( l.is_record ) l.type = Type::Void;
        f_.locals.push_back( l );
        const int n = static_cast<int>( f_.locals.size() ) - 1;
        locals_.emplace( handle, n );
        return( n );
    }

    // --- the function ---
    struct Convention {
        bool first_to_last = false;     // the order in which the arguments are pushed
        bool callee_pops = false;
        bool fastcall = false;                      // in registers, as _fastcall has it
        const hw_reg_set* registers = nullptr;      // in these registers
        bool in_registers() const { return( fastcall || registers != nullptr ); }
    };
    class Registers {
    public:
        explicit Registers( const Convention& c ) { if( c.registers != nullptr ) named_.emplace( c.registers ); }
        std::int8_t take( Type type, bool pointer ) { return( named_ ? named_->take( type ) : fastcall_.take( type, pointer ) ); }

    private:
        Fastcall fastcall_;
        std::optional<NamedRegisters> named_;
    };
    Convention convention_of( SYM_HANDLE handle )
    {
        SYM_ENTRY sym;
        SymGet( front_, &sym, handle );
        if( sym.flags & SYM_INTRINSIC ) {       // (it is called here: what is done in place was, by now; Open Watcom's own way to do that is not wanted)
            sym.flags &= ~SYM_INTRINSIC;
            SymReplace( front_, &sym, handle );
        }
        const auto cclass = static_cast<call_class>( reinterpret_cast<pointer_uint>( FEAuxInfo( front_, handle, FEINF_CALL_CLASS ) ) );
        const auto target = static_cast<call_class_target>( reinterpret_cast<pointer_uint>( FEAuxInfo( front_, handle, FEINF_CALL_CLASS_TARGET ) ) );
        if( target & ( FECALL_X86_INTERRUPT | FECALL_X86_GROW_STACK | FECALL_X86_TOUCH_STACK | FECALL_X86_PROLOG_HOOKS | FECALL_X86_EPILOG_HOOKS | FECALL_X86_THUNK_PROLOG
          | FECALL_X86_EMIT_FUNCTION_NAME ) ) throw NotTaken( "a convention of its own" );
        if( cclass & ( FECALL_GEN_MAKE_CALL_INLINE | FECALL_GEN_PARMS_BY_ADDRESS | FECALL_GEN_SETJMP_KLUGE ) ) throw NotTaken( "a call made in place" );
        const aux_info* inf = FindInfo( front_, &sym, handle );
        if( inf->code != NULL ) throw NotTaken( "a call made in place" );
        if( target & FECALL_X86_SPECIAL_RETURN ) {      // (where every function here has its result)
            const TYPEPTR called = function_type( handle );
            const int size = called == NULL ? 0 : own::size_of( type_of( called->object ) );
            if( !( size == 4 && HW_CEqual( inf->returns, HW_DX_AX ) ) && !( size == 2 && HW_CEqual( inf->returns, HW_AX ) ) ) throw NotTaken( "a result in a register of its own" );
        }
        const bool cdecl_like = inf == &CdeclInfo( front_ ) || inf == front_.callinfo.DftCallConv || inf->parms == CdeclInfo( front_ ).parms;
        const bool fastcall = is_fastcall( front_, handle );
        if( !fastcall && ( inf == &FastcallInfo( front_ ) || inf == &WatcallInfo( front_ ) || inf->parms == NULL || inf->parms == WatcallInfo( front_ ).parms ) ) throw NotTaken( "arguments in registers" );
        // (every function here keeps SI, DI and BP, and no other)
        if( !HW_CSubset( inf->save, HW_SI ) || !HW_CSubset( inf->save, HW_DI ) || !HW_CSubset( inf->save, HW_BP ) ) throw NotTaken( "a function that keeps fewer registers" );
        if( !HW_CSubset( inf->save, HW_SP ) ) {
            if( handle == function_ ) throw NotTaken( "a function that leaves SP elsewhere" );
            f_.loses_sp = true;
        }
        if( handle == function_ && !fastcall && !cdecl_like && ( HW_COvlap( inf->save, HW_ABCD ) || HW_COvlap( inf->save, HW_ES ) ) ) throw NotTaken( "a function that keeps more registers" );
        const bool reversed = ( cclass & FECALL_GEN_REVERSE_PARMS ) != 0, caller_pops = ( cclass & FECALL_GEN_CALLER_POPS ) != 0;
        if( !fastcall && reversed && caller_pops ) throw NotTaken( "a convention of its own" );
        far_ = ( target & FECALL_X86_FAR_CALL ) != 0;
        loads_ds_ = ( target & FECALL_X86_LOAD_DS_ON_ENTRY ) != 0;
        windows_ = ( target & FECALL_X86_PROLOG_FAT_WINDOWS ) != 0;
        return( Convention{ fastcall || reversed, fastcall || !caller_pops, fastcall, fastcall || cdecl_like ? nullptr : inf->parms } );
    }

    void about_the_function()
    {
        SYM_ENTRY sym;
        SymGet( front_, &sym, function_ );
        if( FEAttr( front_, static_cast<cg_sym_handle>( function_ ) ) & ( FE_COMMON | FE_NAKED | FE_THREAD_DATA ) ) throw NotTaken( "a function of its own kind" );
        if( sym.mods & FLAG_SAVEREGS ) throw NotTaken( "_saveregs" );
        TYPEPTR typ = sym.sym_type;
        SkipTypedefs( typ );
        result_ = type_of( typ->object );
        f_.result = result_;
        const Convention convention = convention_of( function_ );
        const bool in_registers = convention.in_registers();
        // (Microsoft C has none with `...`; DS is loaded through AX, which holds an argument)
        if( in_registers && ( loads_ds_ || ( sym.mods & FLAG_EXPORT ) != 0 || takes_more( typ ) ) ) throw NotTaken( "_fastcall of another kind" );
        f_.keeps_frame = ( front_.cvars.TargetSwitches & ( CGSW_X86_WINDOWS | CGSW_X86_NEED_STACK_FRAME ) ) != 0;
        f_.far_code = far_;
        f_.far_routines = big_code();
        f_.load_ds = loads_ds_;
        f_.floating_stack = loads_ds_ || ( front_.cvars.TargetSwitches & CGSW_X86_FLOATING_SS ) != 0;   // (-zu)
        if( loads_ds_ ) f_.data_segment = name( { own::ObjectName::Kind::DataGroup, nullptr, nullptr, 0 } );
        if( sym.flags & SYM_CHECK_STACK ) {
            f_.check_by_cx = convention.in_registers();
            f_.stack_check = library_routine( f_.check_by_cx ? ( big_code() ? "_aFrchkstk" : "_aNrchkstk" ) : big_code() ? "_aFchkstk" : "_aNchkstk" );
        }
        f_.windows_entry = windows_ || ( far_ && !in_registers && ( front_.cvars.TargetSwitches & CGSW_X86_WINDOWS ) != 0 );
        f_.quick = ( front_.cvars.GenSwitches & CGSW_GEN_NO_OPTIMIZATION ) != 0;
        f_.processor = GetCpu( front_.cvars.ProcRevision );
        f_.favour_size = front_.cvars.OptSize > 50;   // (50: neither is asked for)
        f_.shortest = f_.favour_size && ( front_.cvars.GenSwitches & CGSW_GEN_SUPER_OPTIMAL ) != 0;   // (-oh)
        std::vector<SYM_HANDLE> parms;
        for( SYM_HANDLE h = sym.u.func.parms; h != SYM_NULL; ) {
            SYM_ENTRY p;
            SymGet( front_, &p, h );
            if( p.sym_type->decl_type == TYP_DOT_DOT_DOT ) break;
            parms.push_back( h );
            h = p.handle;
        }
        int at = 0;
        const auto place = [&]( SYM_HANDLE h ) {
            SYM_ENTRY p;
            SymGet( front_, &p, h );
            own::Local& l = f_.locals[static_cast<std::size_t>( local( h, p ) )];
            l.parameter = true;
            if( l.passed >= 0 ) return;
            l.offset = at;
            at += ( l.size + 1 ) & ~1;
        };
        Registers registers( convention );
        for( const SYM_HANDLE h : parms ) {     // (numbered in their order whatever their place)
            SYM_ENTRY p;
            SymGet( front_, &p, h );
            const int n = local( h, p );
            if( in_registers ) f_.locals[static_cast<std::size_t>( n )].passed = registers.take( type_of( p.sym_type ), is_pointer( p.sym_type ) );
        }
        if( convention.first_to_last ) for( auto h = parms.rbegin(); h != parms.rend(); ++h ) place( *h );
        else for( const SYM_HANDLE h : parms ) place( h );
        if( convention.callee_pops ) f_.pops = at;
        if( f_.quick ) declare( sym.u.func.locals );
    }

    // Without optimization every variable has its place, whether it is used or not.
    void declare( SYM_HANDLE handle )
    {
        while( handle != SYM_NULL ) {
            SYM_ENTRY sym;
            SymGet( front_, &sym, handle );
            if( is_automatic( sym ) && ( sym.flags & SYM_FUNC_RETURN_VAR ) == 0 ) local( handle, sym );
            handle = sym.handle;
        }
    }

    // --- records ---
    static bool is_record( TYPEPTR typ )
    {
        SkipTypedefs( typ );
        return( typ->decl_type == TYP_STRUCT || typ->decl_type == TYP_UNION );
    }
    // Where a record that is used as a value is; `whole`: it is all of a variable.
    Node* record_address( TREEPTR t, bool& whole )
    {
        const OPNODE& op = t->op;
        whole = false;
        switch( op.opr ) {
        case OPR_PUSHSYM: case OPR_PUSHADDR: {
            bool is_volatile = false;
            Node* address = symbol_address( op.u2.sym_handle, is_volatile );
            if( address->op == Op::CodeAddress ) break;
            whole = true;
            return( address );
        }
        case OPR_POINTS:
            pointer_type( op.flags );
            return( expr( only( t ) ) );
        case OPR_DOT: case OPR_ARROW: {
            Node* a = expr( t->left );
            return( add_to_address( a, expr( t->right ) ) );
        }
        case OPR_INDEX:
            return( element_address( t ) );
        case OPR_ADDROF: case OPR_NOP:
            return( record_address( only( t ), whole ) );
        default: break;
        }
        throw NotTaken( "a record as a value" );
    }
    // The same place a number of bytes further on.
    Node* further( const Node* address, int by )
    {
        Node* n = f_.make( address->op, address->type );
        *n = *address;
        n->value += by;
        return( n );
    }
    Node* record_assignment( TREEPTR t )
    {
        const int size = static_cast<int>( SizeOfArg( front_, t->op.u2.result_type ) );
        const bool is_volatile = ( t->op.flags & OPFLAG_VOLATILE ) != 0;
        bool whole_to = false, whole_from = false;
        Node* to = record_address( t->left, whole_to );
        Node* from = record_address( t->right, whole_from );
        const auto assigned = [&]( Type type, Node* at, Node* source ) {
            Node* n = make( Op::Assign, type, at, load( source, type, is_volatile ) );
            n->is_volatile = is_volatile;
            return( n );
        };
        const auto type_of_size = []( int bytes ) { return( bytes >= 4 ? Type::I32 : bytes >= 2 ? Type::U16 : Type::U8 ); };
        // one that is as wide as a number is moved as one
        if( size == 1 || size == 2 || size == 4 ) return( assigned( type_of_size( size ), to, from ) );
        // two near variables of 8 bytes and less are moved a piece at a time, when speed is wanted
        const auto in_data = [&]( const Node* n ) {
            return( n->type != Type::Far && ( n->op == Op::GlobalAddress || ( n->op == Op::LocalAddress && !f_.floating_stack ) ) );
        };
        if( !f_.quick && !f_.favour_size && size <= 8 && whole_to && whole_from && in_data( to ) && in_data( from ) ) {
            Node* all = nullptr;
            for( int at = 0; at < size; ) {
                const int piece = size - at >= 4 ? 4 : size - at >= 2 ? 2 : 1;
                Node* one = assigned( type_of_size( piece ), further( to, at ), further( from, at ) );
                all = all == nullptr ? one : make( Op::Comma, one->type, all, one );
                at += piece;
            }
            return( all );
        }
        Node* n = make( Op::Copy, Type::Void, to, from );
        n->value = size;
        return( n );
    }
    Node* record_argument( TREEPTR parm )
    {
        const int size = static_cast<int>( SizeOfArg( front_, parm->op.u2.result_type ) );
        bool whole = false;
        Node* from = record_address( parm->right, whole );
        const bool is_volatile = ( parm->right->op.flags & OPFLAG_VOLATILE ) != 0;
        // one of a byte or a word is that number
        if( size <= 2 ) return( load( from, size == 1 ? Type::U8 : Type::U16, is_volatile ) );
        Node* n = make( Op::Record, Type::Void, from );
        n->value = size;
        n->is_volatile = is_volatile;
        return( n );
    }
    // The address of an element of an array.
    Node* element_address( TREEPTR t )
    {
        Node* a = expr( t->left );
        Node* by = cast( expr( t->right ), Type::I16 );
        const int size = static_cast<int>( SizeOfArg( front_, t->op.u2.result_type ) );
        if( size != 1 ) by = make( Op::Mul, Type::I16, by, f_.constant( Type::I16, static_cast<std::int16_t>( size ) ) );
        return( add_to_address( a, by ) );
    }

    // --- expressions ---
    Node* make( Op op, Type type, Node* a = nullptr, Node* b = nullptr )
    {
        Node* n = f_.make( op, type );
        n->a = a;
        n->b = b;
        return( n );
    }
    static bool starts_in_frame( const Node* n )
    {
        if( n->op == Op::LocalAddress ) return( true );
        // (made far and near again, it is the same address)
        if( n->op == Op::Cast && own::size_of( n->type ) == 2 && own::size_of( n->a->type ) >= 2 ) return( starts_in_frame( n->a->op == Op::MakeFar ? n->a->b : n->a ) );
        return( ( ( n->op == Op::Add || n->op == Op::Sub ) && starts_in_frame( n->a ) ) || ( n->op == Op::Add && starts_in_frame( n->b ) ) );
    }
    Node* cast( Node* n, Type type )
    {
        if( type == Type::Void || n->type == type ) return( n );
        if( n->type == Type::Void ) throw NotTaken( "the value of nothing" );
        if( type == Type::Far && own::size_of( n->type ) < 4 ) {
            if( n->op == Op::Constant ) return( f_.constant( Type::Far, own_zero_extended( n ) ) );
            Node* segment = f_.make( Op::SegmentRegister, Type::U16 );
            segment->value = starts_in_frame( n ) ? kSS : kDS;
            if( n->op == Op::CodeAddress ) throw NotTaken( "a near function's far address" );
            return( make( Op::MakeFar, Type::Far, segment, cast( n, Type::U16 ) ) );
        }
        return( make( Op::Cast, type, n ) );
    }
    static std::int32_t own_zero_extended( const Node* n ) { return( n->type == Type::U16 ? n->value & 0xFFFF : n->value ); }

    static TREEPTR only( TREEPTR t )
    {
        if( ( t->left != NULL ) == ( t->right != NULL ) ) throw NotTaken( "an operator with another number of parts" );
        return( t->left != NULL ? t->left : t->right );
    }
    Node* load( Node* address, Type type, bool is_volatile )
    {
        if( type == Type::Void ) throw NotTaken( "the value of nothing" );
        Node* n = make( Op::Load, type, address );
        n->is_volatile = is_volatile;
        return( n );
    }
    // What an lvalue operator gives: its address, or what is there.
    Node* lvalue( const OPNODE& op, Node* address )
    {
        pointer_type( op.flags );
        if( ( op.flags & OPFLAG_RVALUE ) == 0 ) return( address );
        return( load( address, type_of( op.u2.result_type ), ( op.flags & OPFLAG_VOLATILE ) != 0 ) );
    }
    Node* add_to_address( Node* address, Node* by )
    {
        if( address->type != Type::Far && own::size_of( address->type ) != 2 ) throw NotTaken( "an address of another kind" );
        Node* const n = make( Op::Add, address->type, address, cast( by, Type::U16 ) );
        n->of_address = true;
        return( n );
    }

    Node* symbol_address( SYM_HANDLE handle, bool& is_volatile )
    {
        SYM_ENTRY sym;
        SymGet( front_, &sym, handle );
        is_volatile = ( sym.mods & FLAG_VOLATILE ) != 0;
        if( sym.flags & SYM_FUNC_RETURN_VAR ) throw NotTaken( "the function's result" );
        if( sym.flags & SYM_FUNCTION ) {
            const aux_info* inf = FindInfo( front_, &sym, handle );
            if( inf->code != NULL ) throw NotTaken( "a function made in place" );
            const bool far = ( sym.mods & FLAG_FAR ) != 0 || ( ( sym.mods & FLAG_NEAR ) == 0 && big_code() );
            Node* n = f_.make( Op::CodeAddress, far ? Type::Far : Type::U16 );
            n->symbol = symbol( handle );
            return( n );
        }
        if( is_automatic( sym ) || locals_.count( handle ) != 0 ) {
            Node* n = f_.make( Op::LocalAddress, Type::U16 );
            n->local = local( handle, sym );
            return( n );
        }
        // one in the code segment is reached through CS: a far address with that for its segment
        if( ( sym.mods & FLAG_BASED ) != 0 && ( sym.mods & FLAG_HUGE ) == 0 && sym.u.var.segid == SEG_CODE ) {
            Node* segment = f_.make( Op::SegmentRegister, Type::U16 );
            segment->value = kCS;
            Node* offset = f_.make( Op::GlobalAddress, Type::U16 );
            offset->symbol = symbol( handle );
            return( make( Op::MakeFar, Type::Far, segment, offset ) );
        }
        if( sym.flags & SYM_BASED_STACK_VARS ) throw NotTaken( "a variable in the stack's segment" );
        const bool in_segment = ( sym.mods & FLAG_BASED ) != 0 && sym.u.var.segid != SEG_NULL;     // (as a far variable)
        if( ( sym.mods & FLAG_HUGE ) != 0 || ( ( sym.mods & FLAG_BASED ) != 0 && !in_segment ) ) throw NotTaken( "a huge or based variable" );
        Node* n = f_.make( Op::GlobalAddress, in_segment || ( sym.mods & FLAG_FAR ) != 0 ? Type::Far : Type::U16 );
        n->symbol = symbol( handle );
        return( n );
    }

    static bool works_on_low_bits( Op op ) { return( op == Op::Add || op == Op::Sub || op == Op::And || op == Op::Or || op == Op::Xor || op == Op::Shl ); }

    Node* update( const OPNODE& op, Op binary, Node* address, Node* by, bool old_value )
    {
        const Type type = type_of( op.u2.result_type );
        const bool shifts = binary == Op::Shl || binary == Op::Shr;
        // (what it is worked out as: the wider type of the two, unsigned when either is)
        const auto grown = []( Type a ) { return( own::size_of( a ) < 2 ? Type::I16 : a ); };
        const Type left = grown( type ), right = grown( by->type );
        const Type wide = shifts || own::size_of( left ) > own::size_of( right ) || ( own::size_of( left ) == own::size_of( right ) && !own::is_signed( left ) ) ? left : right;
        if( works_on_low_bits( binary ) || binary == Op::Shr || ( own::size_of( type ) == 4 && type == wide ) ) {
            if( type == Type::Far && binary != Op::Add && binary != Op::Sub ) throw NotTaken( "a change of a far pointer" );
            Node* n = make( Op::Update, type, address, cast( by, shifts || type == Type::Far ? Type::U16 : type ) );
            n->binary = binary;
            n->old_value = old_value;
            n->is_volatile = ( op.flags & OPFLAG_VOLATILE ) != 0;
            return( n );
        }
        if( f_.quick ) {
            Node* n = make( Op::Update, type, address, cast( by, wide ) );
            n->binary = binary;
            n->old_value = old_value;
            return( n );
        }
        if( old_value || changes( address ) || ( op.flags & OPFLAG_VOLATILE ) ) throw NotTaken( "a change in place" );

        Node* value = make( binary, wide, cast( load( address, type, false ), wide ), cast( by, shifts ? Type::U16 : wide ) );
        value->in_place = true;
        return( make( Op::Assign, type, address, cast( value, type ) ) );
    }
    static bool changes( const Node* n )
    {
        if( n->op == Op::Assign || n->op == Op::Update || n->op == Op::Call || n->op == Op::Copy ) return( true );
        for( const Node* k : { n->a, n->b, n->c } )
            if( k != nullptr && changes( k ) ) return( true );
        return( false );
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

    Node* expr( TREEPTR t )
    {
        const OPNODE& op = t->op;
        switch( op.opr ) {
        case OPR_PUSHINT: {
            Type type = Type::Void;
            switch( op.u1.const_type ) {
            case TYP_BOOL: case TYP_UCHAR: type = Type::U8; break;
            case TYP_CHAR: type = Type::I8; break;
            case TYP_SHORT: case TYP_INT: type = Type::I16; break;
            case TYP_USHORT: case TYP_UINT: type = Type::U16; break;
            case TYP_LONG: type = Type::I32; break;
            case TYP_ULONG: type = Type::U32; break;
            case TYP_POINTER: type = pointer_type( op.flags ); break;
            default: throw NotTaken( "a number of another kind" );
            }
            std::int32_t v = static_cast<std::int32_t>( op.u2.ulong_value );
            if( type == Type::I8 ) v = static_cast<std::int8_t>( v );
            if( type == Type::U8 ) v = static_cast<std::uint8_t>( v );
            if( type == Type::I16 ) v = static_cast<std::int16_t>( v );
            if( type == Type::U16 ) v = static_cast<std::uint16_t>( v );
            return( f_.constant( type, v ) );
        }
        case OPR_PUSHSYM: {
            SYM_ENTRY sym;
            SymGet( front_, &sym, op.u2.sym_handle );
            bool is_volatile = false;
            Node* address = symbol_address( op.u2.sym_handle, is_volatile );
            if( address->op == Op::CodeAddress ) return( address );
            return( load( address, type_of( sym.sym_type ), is_volatile || ( op.flags & OPFLAG_VOLATILE ) ) );
        }
        case OPR_PUSHADDR: {
            bool is_volatile = false;
            return( symbol_address( op.u2.sym_handle, is_volatile ) );
        }
        case OPR_PUSHSTRING: {
            const STR_HANDLE text = op.u2.string_handle;
            if( text->flags & STRLIT_CONST ) throw NotTaken( "a string among the code" );
            Emit1String( front_, text );
            Node* n = f_.make( Op::GlobalAddress, ( text->flags & STRLIT_FAR ) ? Type::Far : Type::U16 );
            n->symbol = name( { own::ObjectName::Kind::Text, nullptr, text->back_handle, StringSegment( front_, text ) } );
            return( n );
        }
        case OPR_PUSHSEG: {
            const SYM_HANDLE h = op.u2.sym_handle;
            if( h == SYM_NULL ) return( f_.constant( Type::U16, 0 ) );
            if( h == front_.cvars.Sym_CS ) throw NotTaken( "the code's selector" );
            if( h == front_.cvars.Sym_SS ) {
                Node* n = f_.make( Op::SegmentRegister, Type::U16 );
                n->value = kSS;
                return( n );
            }
            Node* n = f_.make( Op::SegmentOf, Type::U16 );
            n->symbol = symbol( h );
            return( n );
        }
        case OPR_NEG: { const Type type = type_of( op.u2.result_type ); return( make( Op::Negate, type, cast( expr( only( t ) ), type ) ) ); }
        case OPR_COM: { const Type type = type_of( op.u2.result_type ); return( make( Op::Complement, type, cast( expr( only( t ) ), type ) ) ); }
        case OPR_NOT: return( make( Op::Not, Type::I16, expr( only( t ) ) ) );
        case OPR_ADDROF: case OPR_NOP: return( expr( only( t ) ) );
        case OPR_ADD: case OPR_SUB: case OPR_MUL: case OPR_DIV: case OPR_MOD: case OPR_OR: case OPR_AND: case OPR_XOR: case OPR_RSHIFT: case OPR_LSHIFT: {
            const Type type = is_place_in_segment( op.u2.result_type ) ? Type::Far : type_of( op.u2.result_type );
            const Op binary = *binary_of( op.opr );
            const bool shifts = binary == Op::Shl || binary == Op::Shr;
            Node* a = expr( t->left );
            Node* b = expr( t->right );
            // (a near address made far after a number was added to it: the front end folds the two)
            if( type == Type::Far && ( binary == Op::Add || binary == Op::Sub ) && own::size_of( a->type ) == 2 && own::size_of( b->type ) == 2 )
                return( cast( make( binary, Type::U16, cast( a, Type::U16 ), cast( b, Type::U16 ) ), Type::Far ) );
            if( type == Type::Far ) {
                if( binary != Op::Add && binary != Op::Sub ) throw NotTaken( "far pointers in an operator" );
                if( a->type != Type::Far ) {
                    if( binary == Op::Sub || b->type != Type::Far ) throw NotTaken( "far pointers in an operator" );
                    std::swap( a, b );
                }
                if( binary == Op::Add && a->op == Op::MakeFar && a->b->op == Op::GlobalAddress && b->op == Op::Constant ) {
                    a->b->value += b->value;
                    return( a );
                }
                return( make( binary, type, a, cast( b, Type::U16 ) ) );
            }
            Node* const n = make( binary, type, cast( a, type ), cast( b, shifts ? Type::U16 : type ) );
            n->of_address = is_pointer( op.u2.result_type );
            return( n );
        }
        case OPR_CMP: {
            const Type type = type_of( op.u2.compare_type );
            Node* n = make( Op::Compare, Type::I16, cast( expr( t->left ), type ), cast( expr( t->right ), type ) );
            switch( op.u1.cc ) {
            case CC_EQ: n->relation = own::Relation::Equal; break;
            case CC_NE: n->relation = own::Relation::NotEqual; break;
            case CC_LT: n->relation = own::Relation::Less; break;
            case CC_LE: n->relation = own::Relation::LessEqual; break;
            case CC_GT: n->relation = own::Relation::Greater; break;
            case CC_GE: n->relation = own::Relation::GreaterEqual; break;
            default: throw NotTaken( "a comparison of another kind" );
            }
            if( type == Type::Far && n->relation != own::Relation::Equal && n->relation != own::Relation::NotEqual ) {     // (their offsets' order)
                const auto offset = [&]( Node* p ) { return( p->op == Op::Load ? load( p->a, Type::U16, p->is_volatile ) : cast( p, Type::U16 ) ); };
                n->a = offset( n->a );
                n->b = offset( n->b );
            }
            return( n );
        }
        case OPR_OR_OR: return( make( Op::OrOr, Type::I16, expr( t->left ), expr( t->right ) ) );
        case OPR_AND_AND: return( make( Op::AndAnd, Type::I16, expr( t->left ), expr( t->right ) ) );
        case OPR_QUESTION: {
            const Type type = type_of( op.u2.result_type );
            if( t->right == NULL || t->right->op.opr != OPR_COLON ) throw NotTaken( "a choice of another form" );
            Node* n = make( Op::Choose, type, expr( t->left ), cast( expr( t->right->left ), type ) );
            n->c = cast( expr( t->right->right ), type );
            return( n );
        }
        case OPR_COMMA: {
            const Type type = type_of( op.u2.result_type );
            Node* a = expr( t->left );
            Node* b = expr( t->right );
            return( make( Op::Comma, type == Type::Void ? b->type : type, a, cast( b, type ) ) );
        }
        case OPR_EQUALS: {
            if( is_record( op.u2.result_type ) ) return( record_assignment( t ) );
            const Type type = type_of( op.u2.result_type );
            Node* a = expr( t->left );
            if( Node* const place = place_at_entry( a ) ) a = place;
            Node* n = make( Op::Assign, type, a, cast( expr( t->right ), type ) );
            n->is_volatile = ( op.flags & OPFLAG_VOLATILE ) != 0;
            return( n );
        }
        case OPR_OR_EQUAL: case OPR_AND_EQUAL: case OPR_XOR_EQUAL: case OPR_RSHIFT_EQUAL: case OPR_LSHIFT_EQUAL: case OPR_PLUS_EQUAL: case OPR_MINUS_EQUAL:
        case OPR_TIMES_EQUAL: case OPR_DIV_EQUAL: case OPR_MOD_EQUAL: case OPR_POSTINC: case OPR_POSTDEC: {
            Node* a = expr( t->left );
            Node* b = expr( t->right );
            return( update( op, *binary_of( op.opr ), a, b, op.opr == OPR_POSTINC || op.opr == OPR_POSTDEC ) );
        }
        case OPR_POINTS: {
            pointer_type( op.flags );
            Node* a = expr( only( t ) );
            TYPEPTR typ = op.u2.result_type;
            SkipTypedefs( typ );
            if( typ->object == NULL ) throw NotTaken( "what a pointer of no kind leads to" );
            if( ( op.flags & OPFLAG_RVALUE ) == 0 ) return( a );
            if( Node* const place = place_at_entry( a ) ) a = place;
            return( load( a, type_of( typ->object ), ( op.flags & OPFLAG_VOLATILE ) != 0 ) );
        }
        case OPR_DOT: case OPR_ARROW: {
            Node* a = expr( t->left );
            return( lvalue( op, add_to_address( a, expr( t->right ) ) ) );
        }
        case OPR_INDEX:
            return( lvalue( op, element_address( t ) ) );
        case OPR_CONVERT: {
            TYPEPTR typ = op.u2.result_type;
            SkipTypedefs( typ );
            Node* a = expr( only( t ) );
            if( typ->decl_type == TYP_VOID || ( is_place_in_segment( typ ) && a->type == Type::Far ) ) return( a );
            if( is_place_in_segment( typ ) && typ->u.p.segid == SEG_STACK ) {   // (`_based(_segname("_STACK")) *`: a near address in the stack's segment)
                Node* segment = f_.make( Op::SegmentRegister, Type::U16 );
                segment->value = kSS;
                return( make( Op::MakeFar, Type::Far, segment, cast( a, Type::U16 ) ) );
            }
            return( cast( a, type_of( typ ) ) );
        }
        case OPR_CONVERT_SEG: {
            Node* a = cast( expr( only( t ) ), Type::Far );
            if( a->op == Op::MakeFar ) return( a->a );
            return( make( Op::Shr, Type::U32, cast( a, Type::U32 ), f_.constant( Type::U16, 16 ) ) );
        }
        case OPR_FARPTR: {
            Node* segment = cast( expr( t->left ), Type::U16 );
            return( make( Op::MakeFar, Type::Far, segment, cast( expr( t->right ), Type::U16 ) ) );
        }
        case OPR_CALL: return( call( t ) );
        default: throw NotTaken( "operator " + std::to_string( static_cast<int>( op.opr ) ) );
        }
    }

    // The type of a function that is called, by its own name or through a pointer.
    TYPEPTR function_type( SYM_HANDLE called )
    {
        SYM_ENTRY sym;
        SymGet( front_, &sym, called );
        TYPEPTR typ = sym.sym_type;
        SkipTypedefs( typ );
        if( typ->decl_type == TYP_POINTER ) {
            typ = typ->object;
            SkipTypedefs( typ );
        }
        return( typ->decl_type == TYP_FUNCTION ? typ : NULL );
    }

    // A byte is a word where no parameter of a byte is declared for it: without a prototype and after `...` (C's promotion, which the
    // front end leaves to the code generator), for a parameter of a word (it drops the conversion of a choice whose test is a number),
    // and for an enum, which is an int to Microsoft C.
    void widen( std::vector<Node*>& arguments, TYPEPTR function, bool old_style )
    {
        const TYPEPTR* parm = function != NULL ? function->u.fn.parms : NULL;
        for( Node*& a : arguments ) {
            TYPEPTR to = NULL;
            if( parm != NULL && *parm != NULL && ( *parm )->decl_type != TYP_DOT_DOT_DOT ) {
                to = *parm++;
                SkipTypedefs( to );
            }
            if( own::size_of( a->type ) != 1 || ( to != NULL && is_record( to ) ) ) continue;
            if( to == NULL || to->decl_type == TYP_ENUM ) a = cast( a, Type::I16 );
            else if( to->decl_type != TYP_VOID && own::size_of( type_of( to ) ) > 1 ) a = cast( a, old_style ? Type::I16 : type_of( to ) );
        }
    }

    static bool is_pointer( TYPEPTR typ )
    {
        SkipTypedefs( typ );
        return( typ->decl_type == TYP_POINTER );
    }
    static bool takes_more( TYPEPTR function )
    {
        if( function == NULL || function->u.fn.parms == NULL ) return( false );
        for( const TYPEPTR* parm = function->u.fn.parms; *parm != NULL; ++parm )
            if( ( *parm )->decl_type == TYP_DOT_DOT_DOT ) return( true );
        return( false );
    }

    // The selector that a function made in place gives, when that is all it does (`#pragma aux f = "mov ax,ss" value [ax]`, or
    // "mov ax,seg name"); a null pointer when it does something else.
    Node* segment_given( SYM_HANDLE handle )
    {
        SYM_ENTRY sym;
        const byte_seq* code = FindInfo( front_, &sym, handle )->code;
        if( code == NULL ) return( nullptr );
        const byte* data = code->data;
        if( code->relocs ) {    // (mov ax, then the fixup: its kind, the name, a number)
            BYTE_SEQ_SYM of = nullptr;
            BYTE_SEQ_OFF offset = 0;
            if( code->length != 3 + sizeof( of ) + sizeof( offset ) || data[0] != 0xB8 || data[1] != FLOATING_FIXUP_BYTE || data[2] != FIX_SYM_SEGMENT ) return( nullptr );
            std::memcpy( &of, data + 3, sizeof( of ) );
            Node* n = f_.make( Op::SegmentOf, Type::U16 );
            n->symbol = symbol( static_cast<SYM_HANDLE>( of ) );
            return( n );
        }
        if( code->length == 3 && data[0] == 0x8D && data[1] == 0x46 && data[2] == 2 ) return( entry_stack() );   // (lea ax,[bp+2])
        if( code->length != 2 || data[0] != 0x8C || ( data[1] != 0xC8 && data[1] != 0xD0 && data[1] != 0xD8 ) ) return( nullptr );
        Node* n = f_.make( Op::SegmentRegister, Type::U16 );
        n->value = data[1] == 0xC8 ? kCS : data[1] == 0xD0 ? kSS : kDS;
        return( n );
    }

    // Where the return address is, as an address in the stack's segment: a parameter of no name whose place that is.
    Node* entry_stack()
    {
        if( entry_stack_ < 0 ) {
            own::Local l;
            l.type = Type::Void;
            l.is_record = true;
            l.is_volatile = true;
            l.has_address = true;
            l.parameter = true;
            l.offset = far_ ? -4 : -2;
            f_.locals.push_back( l );
            entry_stack_ = static_cast<int>( f_.locals.size() ) - 1;
        }
        Node* n = f_.make( Op::LocalAddress, Type::U16 );
        n->local = entry_stack_;
        return( n );
    }

    static const Node* without_casts( const Node* n )
    {
        while( n->op == Op::Cast && own::size_of( n->type ) == 2 ) n = n->a;
        return( n );
    }
    // `address`, when it is far and a known distance from there, as the place in the frame that it is; else a null pointer.
    Node* place_at_entry( const Node* address )
    {
        if( entry_stack_ < 0 || address->op != Op::MakeFar || address->a->op != Op::SegmentRegister || address->a->value != kSS ) return( nullptr );
        std::int32_t distance = 0;
        const Node* n = address->b;
        const auto is_word = []( const Node* x ) { return( own::size_of( x->type ) == 2 || x->op == Op::Constant ); };
        for( ;; ) {
            const Node* number = n->op == Op::Add ? ( without_casts( n->b )->op == Op::Constant ? n->b : n->a ) : nullptr;
            if( number != nullptr && without_casts( number )->op == Op::Constant ) {
                distance += without_casts( number )->value;
                n = number == n->b ? n->a : n->b;
            } else if( n->op == Op::Cast && is_word( n ) && n->a->op == Op::MakeFar ) n = n->a->b;
            else if( n->op == Op::Cast && is_word( n ) && is_word( n->a ) ) n = n->a;
            else break;
        }
        if( n->op != Op::LocalAddress || n->local != entry_stack_ ) return( nullptr );
        Node* place = entry_stack();
        place->value = n->value + distance;
        return( place );
    }

    // --- the library's functions in place ---
    struct InPlace
    {
        own::Library function;
        int addresses;          // the first arguments; what follows are words
        std::size_t arguments;
        int gives;              // the bytes of its result, or 0: its first argument
    };
    // Which function of the library is called, where it may be done in place (OPFLAG_IN_PLACE): not one that is declared in another way than the
    // library's.
    std::optional<InPlace> library_function( SYM_HANDLE called, const std::vector<Node*>& arguments, Type result )
    {
        using own::Library;
        static const std::map<std::string_view, InPlace> kFunctions{
            { "strcpy", { Library::Strcpy, 2, 2, 0 } }, { "strcat", { Library::Strcat, 2, 2, 0 } }, { "strlen", { Library::Strlen, 1, 1, 2 } },
            { "strcmp", { Library::Strcmp, 2, 2, 2 } }, { "memcpy", { Library::Memcpy, 2, 3, 0 } }, { "memset", { Library::Memset, 1, 3, 0 } },
            { "memcmp", { Library::Memcmp, 2, 3, 2 } } };
        SYM_ENTRY sym;
        SymGet( front_, &sym, called );
        if( sym.attribs.stg_class == SC_STATIC ) return( std::nullopt );
        const TYPEPTR function = function_type( called );
        if( function == NULL || function->u.fn.parms == NULL || takes_more( function ) ) return( std::nullopt );
        std::string_view name = SymName( front_, &sym, called );
        const bool is_far = name.starts_with( "_f" );
        if( is_far ) name.remove_prefix( 2 );
        const auto it = kFunctions.find( name );
        if( it == kFunctions.end() || arguments.size() != it->second.arguments ) return( std::nullopt );
        const InPlace& f = it->second;
        for( std::size_t i = 0; i < arguments.size(); ++i ) {
            const TYPEPTR parm = function->u.fn.parms[i];
            if( parm == NULL || is_pointer( parm ) != ( static_cast<int>( i ) < f.addresses ) ) return( std::nullopt );
            const int size = own::size_of( arguments[i]->type );
            if( is_pointer( parm ) ? size != own::size_of( arguments[0]->type ) || ( is_far && size != 4 ) : size != 2 ) return( std::nullopt );
        }
        if( own::size_of( result ) != ( f.gives != 0 ? f.gives : own::size_of( arguments[0]->type ) ) ) return( std::nullopt );
        return( f );
    }
    // A new variable with this value; `first` gets the step that puts it there.
    Node* kept_in_variable( Node* value, Node*& first )
    {
        own::Local l;
        l.size = own::size_of( value->type );
        l.type = value->type;
        f_.locals.push_back( l );
        const int local = static_cast<int>( f_.locals.size() ) - 1;
        const auto address = [&] {
            Node* a = f_.make( Op::LocalAddress, Type::U16 );
            a->local = local;
            return( a );
        };
        Node* put = make( Op::Assign, value->type, address(), value );
        first = first == nullptr ? put : make( Op::Comma, put->type, first, put );
        return( load( address(), value->type, false ) );
    }
    // Whether it is the same after memory has been written: made of numbers, addresses and variables.
    static bool stays_the_same( const Node* n )
    {
        if( n->op == Op::Load ) return( n->a->op == Op::LocalAddress && !n->is_volatile );
        for( const Node* k : { n->a, n->b, n->c } )
            if( k != nullptr && !stays_the_same( k ) ) return( false );
        return( n->op != Op::Call );
    }
    Node* call_in_place( const InPlace& f, std::vector<Node*> arguments, Type type, bool result_is_used )
    {
        using own::Library;
        Node* first = nullptr;      // what is done before
        for( std::size_t i = 0; i < arguments.size(); ++i ) {
            Node*& a = arguments[i];
            if( changes( a ) || is_volatile( a ) ) {
                if( a->op == Op::Comma && stays_the_same( a->b ) ) {
                    first = first == nullptr ? a->a : make( Op::Comma, a->a->type, first, a->a );
                    a = a->b;
                } else a = kept_in_variable( a, first );
            } else if( i == 0 && f.gives == 0 && result_is_used && !stays_the_same( a ) ) a = kept_in_variable( a, first );
        }
        const Node* const count = f.arguments == 3 ? arguments[2] : nullptr;
        const bool copies_number = f.function == Library::Memcpy && count->op == Op::Constant && ( count->value & 0xFFFF ) < 0x8000;
        Node* n = nullptr;
        if( copies_number ) {       // (as a record of that size)
            const int size = count->value;
            if( size == 2 || size == 4 ) {
                const Type whole = size == 2 ? Type::U16 : Type::U32;
                n = make( Op::Assign, whole, arguments[0], load( arguments[1], whole, false ) );
            } else if( size != 0 ) {
                n = make( Op::Copy, Type::Void, arguments[0], arguments[1] );
                n->value = size;
            }
        } else {
            if( f.function == Library::Memset ) arguments[1] = cast( arguments[1], Type::U8 );
            n = f_.make( Op::Call, f.gives != 0 ? type : Type::Void );
            n->library = f.function;
            n->arguments = arguments;
        }
        if( n == nullptr ) n = first;
        else if( first != nullptr ) n = make( Op::Comma, n->type, first, n );
        if( f.gives != 0 ) return( n );
        if( n == nullptr ) return( cast( arguments[0], type ) );
        return( result_is_used ? make( Op::Comma, type, n, cast( arguments[0], type ) ) : n );
    }
    static bool is_volatile( const Node* n )
    {
        if( n->is_volatile ) return( true );
        for( const Node* k : { n->a, n->b, n->c } )
            if( k != nullptr && is_volatile( k ) ) return( true );
        return( false );
    }

    Node* call( TREEPTR t, bool result_is_used = true )
    {
        const Type type = type_of( t->op.u2.result_type );
        Node* n = f_.make( Op::Call, type );
        std::vector<bool> pointers;
        bool records = false;
        for( TREEPTR parm = t->right; parm != NULL; parm = parm->left ) {      // from the first argument to the last
            if( parm->op.opr != OPR_PARM ) throw NotTaken( "a call of another form" );
            if( is_record( parm->op.u2.result_type ) ) n->arguments.push_back( record_argument( parm ) );
            else n->arguments.push_back( cast( expr( parm->right ), type_of( parm->op.u2.result_type ) ) );
            pointers.push_back( is_pointer( parm->op.u2.result_type ) );
            records = records || is_record( parm->op.u2.result_type );
        }
        const TREEPTR chain = t->left;
        if( chain == NULL ) throw NotTaken( "a call of another form" );
        if( chain->op.opr == OPR_FUNCNAME && n->arguments.empty() )
            if( Node* const segment = segment_given( chain->op.u2.sym_handle ) ) return( cast( segment, type ) );
        const bool far = far_, loads_ds = loads_ds_, windows = windows_;
        const SYM_HANDLE called = chain->op.u2.sym_handle;
        if( chain->op.opr == OPR_FUNCNAME && ( chain->op.flags & OPFLAG_IN_PLACE ) && !records && !f_.quick )
            if( const auto in_place = library_function( called, n->arguments, type ) ) return( call_in_place( *in_place, n->arguments, type, result_is_used ) );
        const Convention convention = convention_of( called );
        const TYPEPTR prototype = function_type( called );
        SYM_ENTRY callee;
        SymGet( front_, &callee, called );
        widen( n->arguments, prototype, ( callee.flags & SYM_OLD_STYLE_FUNC ) != 0 );
        const bool far_call = far_;
        far_ = far;
        loads_ds_ = loads_ds;
        windows_ = windows;
        n->pascal = convention.first_to_last;
        n->callee_pops = convention.callee_pops;
        if( convention.in_registers() ) {
            if( records ) throw NotTaken( "arguments in registers and a record" );
            if( takes_more( prototype ) ) throw NotTaken( "arguments in registers and as many as are given" );
            Registers registers( convention );
            for( std::size_t i = 0; i < n->arguments.size(); ++i )
                n->registers.push_back( registers.take( n->arguments[i]->type, pointers[i] ) );
        }
        if( chain->op.opr == OPR_FUNCNAME ) {
            if( IsInLineFunc( front_, called ) ) throw NotTaken( "a call made in place" );
            Node* target = f_.make( Op::CodeAddress, far_call ? Type::Far : Type::U16 );
            target->symbol = symbol( called );
            n->a = target;
            SYM_ENTRY sym;
            SymGet( front_, &sym, called );
            n->same_segment = ( FEAttr( front_, static_cast<cg_sym_handle>( called ) ) & FE_IMPORT ) == 0 && FESegID( front_, static_cast<cg_sym_handle>( called ) ) == FESegID( front_, static_cast<cg_sym_handle>( function_ ) );
            // the same when it is declared here and defined further down
            if( ( sym.flags & SYM_DEFINED ) == 0 ) n->same_segment = false;
        } else if( chain->op.opr == OPR_CALL_INDIRECT ) {
            // (near or far as the pointer is: the function it points to says nothing of a cast)
            Node* target = expr( only( chain ) );
            n->a = cast( target, own::size_of( target->type ) < 4 ? Type::U16 : Type::Far );
            if( n->a->type == Type::Far && !in_memory( n->a ) ) n->b = call_place();
            if( n->a->type == Type::U16 ) {     // (an address made longer and near again is what it was)
                Node* back = n->a;
                while( back->op == Op::Cast && own::size_of( back->a->type ) >= 2 ) back = back->a;
                if( own::size_of( back->type ) == 2 ) n->a = cast( back, Type::U16 );
            }
        } else throw NotTaken( "a call of another form" );
        return( n );
    }

    static bool in_memory( const Node* n )
    {
        return( n->op == Op::Load || ( n->op == Op::Cast && n->a->op == Op::Load && own::size_of( n->a->type ) == 4 ) );
    }
    // Four bytes of the frame a far address is put in, to call through.
    Node* call_place()
    {
        own::Local l;
        l.size = 4;
        l.type = Type::Void;
        l.is_record = true;
        f_.locals.push_back( l );
        Node* n = f_.make( Op::LocalAddress, Type::U16 );
        n->local = static_cast<int>( f_.locals.size() ) - 1;
        return( n );
    }

    // --- statements ---
    own::Step& step( own::Step::Kind kind )
    {
        own::Step& s = f_.body.emplace_back();
        s.kind = kind;
        return( s );
    }
    void value_step( own::Step::Kind kind, Node* value, int label = -1, bool when = true )
    {
        own::Step& s = step( kind );
        s.value = value;
        s.label = label;
        s.when = when;
    }

    // One statement; true for the function's end.
    bool statement( TREEPTR tree )
    {
        const TREEPTR t = tree->right;
        const OPNODE& op = t->op;
        switch( op.opr ) {
        case OPR_LABELCOUNT: f_.labels = static_cast<int>( op.u2.label_count ) + 1; break;
        case OPR_NOP: break;
        case OPR_NEWBLOCK:
            if( f_.quick ) {
                f_.blocks.push_back( block_ );
                block_ = static_cast<int>( f_.blocks.size() ) - 1;
                declare( op.u2.sym_handle );
            }
            break;
        case OPR_ENDBLOCK: if( f_.quick && block_ > 0 ) block_ = f_.blocks[static_cast<std::size_t>( block_ )]; break;
        case OPR_LABEL: step( own::Step::Kind::Label ).label = op.u2.label_index; break;
        case OPR_CASE: if( op.u2.case_info->gen_label ) step( own::Step::Kind::Label ).label = op.u2.case_info->label; break;
        case OPR_JUMP: step( own::Step::Kind::Jump ).label = op.u2.label_index; break;
        case OPR_JUMPTRUE: value_step( own::Step::Kind::Branch, expr( only( t ) ), op.u2.label_index, true ); break;
        case OPR_JUMPFALSE: value_step( own::Step::Kind::Branch, expr( only( t ) ), op.u2.label_index, false ); break;
        case OPR_RETURN: {
            const TREEPTR next = tree->left;
            if( next == NULL || next->right == NULL ) throw NotTaken( "a return of another form" );
            value_step( own::Step::Kind::Return, cast( expr( only( t ) ), result_ ) );
            break;
        }
        case OPR_SWITCH: {
            Node* value = expr( only( t ) );
            if( own::size_of( value->type ) == 1 ) value = cast( value, Type::I16 );
            value_step( own::Step::Kind::Switch, value );
            const SWITCHPTR info = op.u2.switch_info;
            f_.body.back().label = info->default_label;
            if( f_.quick ) f_.body.back().end = info->end_label;
            for( CASEPTR c = info->case_list; c != NULL; c = c->next_case ) {
                unsigned_64 v = c->value;
                f_.body.back().cases.push_back( { static_cast<std::uint32_t>( U64Low( v ) ), c->label } );
            }
            break;
        }
        case OPR_FUNCEND: step( own::Step::Kind::Return ); return( true );
        case OPR_STMT: case OPR_FUNCTION: case OPR_TRY: case OPR_EXCEPT: case OPR_FINALLY: case OPR_UNWIND: case OPR_END_FINALLY: throw NotTaken( "a statement of another kind" );
        case OPR_CALL: value_step( own::Step::Kind::Evaluate, call( t, false ) ); break;
        default: value_step( own::Step::Kind::Evaluate, expr( t ) ); break;
        }
        return( false );
    }

    FrontRun& front_;
    SYM_HANDLE function_;
    own::Function f_;
    Type result_ = Type::Void;
    std::map<SYM_HANDLE, int> locals_;
    int block_ = 0;
    int entry_stack_ = -1;      // (entry_stack)
    std::vector<own::ObjectName> names_;
    bool far_ = false, loads_ds_ = false, windows_ = false;
};

// Whether a function's arguments come in registers, or it calls one whose do.
bool uses_fastcall( FrontRun& front, TREEPTR t )
{
    if( t == NULL ) return( false );
    if( ( t->op.opr == OPR_FUNCNAME || t->op.opr == OPR_CALL_INDIRECT ) && is_fastcall( front, t->op.u2.sym_handle ) ) return( true );
    return( uses_fastcall( front, t->left ) || uses_fastcall( front, t->right ) );
}

// Open Watcom's generator takes a function that is not taken here. It passes _fastcall's arguments in registers of its own choice, so that a
// caller made by Microsoft's compiler or here would not agree with it: such a function is an error.
void refuse( FrontRun& front, TREEPTR function, const char* why )
{
    const SYM_HANDLE handle = function->right->op.u2.func.sym_handle;
    bool fastcall = is_fastcall( front, handle );
    for( TREEPTR t = function->left; !fastcall && t != NULL && t->right->op.opr != OPR_FUNCEND; t = t->left ) fastcall = uses_fastcall( front, t->right );
    if( !fastcall ) return;
    const std::string said = std::string( SymGetPtr( front, handle )->name ) + ": _fastcall is not done together with this yet: " + why;
    CErr2p( front, ERR_USER_ERROR_MSG, said.c_str() );
}

}  // namespace

TREEPTR generate_own_code( FrontRun& front, TREEPTR function )
{
    static const bool tells = std::getenv( "CB_OWN_CODE_WHY" ) != nullptr;     // each function not taken, and why
    static const bool off = std::getenv( "CB_OWN_CODE_OFF" ) != nullptr;
    if( off || ( front.cvars.TargetSwitches & CGSW_X86_MSC8 ) == 0 ) return( NULL );
    const OPNODE& node = function->right->op;
    if( node.u2.func.flags & FUNC_USES_SEH ) return( NULL );
    try {
        return( Adapter( front, node.u2.func.sym_handle ).run( function ) );
    } catch( const std::exception& e ) {
        if( tells ) std::fprintf( stderr, "%s: %s\n", SymGetPtr( front, node.u2.func.sym_handle )->name, e.what() );
        refuse( front, function, e.what() );
        return( NULL );
    }
}
