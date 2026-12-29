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
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "own_code.h"
#include "build/codegen16/build_tree.hpp"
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
        if( own::is_float( type ) ) return( -1 );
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
// (one that is passed another way: OtherRegisters)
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
            else others_ = true;
        }
        std::ranges::reverse( free_ );
    }
    std::int8_t take( Type type )
    {
        if( own::is_float( type ) ) return( -1 );
        const int size = own::size_of( type );
        while( !free_.empty() && free_.back().size < size ) free_.pop_back();
        if( free_.empty() ) return( -1 );
        const Place place = free_.back();
        if( size <= 2 && place.size == 4 ) others_ = true;
        free_.pop_back();
        return( place.low );
    }
    bool others() const { return( others_ ); }

private:
    struct Place {
        std::int8_t low;    // (of 4 bytes, the high half is in DX)
        int size;
    };
    std::vector<Place> free_;     // (the last one is the next)
    bool others_ = false;         // some argument goes another way
};

// The words of the processor's registers by the numbers codegen16/machine.hpp has for them.
constexpr int kRegisters = 12;
const hw_reg_set kRegisterSets[kRegisters] = {
    HW_D_1( HW_AX ),
    HW_D_1( HW_CX ),
    HW_D_1( HW_DX ),
    HW_D_1( HW_BX ),
    HW_D_1( HW_SP ),
    HW_D_1( HW_BP ),
    HW_D_1( HW_SI ),
    HW_D_1( HW_DI ),
    HW_D_1( HW_ES ),
    HW_D_1( HW_CS ),
    HW_D_1( HW_SS ),
    HW_D_1( HW_DS ),
};
const hw_reg_set& register_of( int number ) { return( kRegisterSets[number] ); }
// A value's places: its words from the lowest on, or one half of a word for a byte.
struct RegisterPlaces {
    std::vector<int> words;
    bool upper_half = false;
};

// Any registers a #pragma aux names for the arguments. A set of the list serves the arguments that follow each other as long as it has what
// one needs; the registers are tried in the order Open Watcom's generator has.
class OtherRegisters {
public:
    explicit OtherRegisters( const hw_reg_set* list ) : set_( list ) {}
    std::optional<RegisterPlaces> take( Type type, bool pointer )
    {
        static constexpr int kDoubles[][2] = {      // (the high one first)
            { 2, 0 }, { 1, 3 }, { 1, 0 }, { 1, 6 }, { 2, 3 }, { 7, 0 }, { 1, 7 }, { 2, 6 }, { 7, 3 }, { 6, 0 }, { 1, 2 }, { 2, 7 }, { 7, 6 }, { 6, 3 }, { 3, 0 } };
        const int size = own::size_of( type );
        std::vector<RegisterPlaces> choices;
        if( size == 1 ) {
            for( const int r : { 0, 2, 3, 1 } )
                for( const bool upper : { false, true } ) choices.push_back( { { r }, upper } );
        } else if( size == 2 ) {
            for( const int r : { 0, 2, 3, 1, 6, 7 } ) choices.push_back( { { r }, false } );
            for( const int r : { 8, 11 } ) choices.push_back( { { r }, false } );
        } else if( size == 4 ) {
            for( const auto& [high, low] : kDoubles ) choices.push_back( { { low, high }, false } );
            if( pointer )
                for( const int segment : { 11, 8 } )
                    for( const int r : { 1, 2, 7, 6, 3, 0 } ) choices.push_back( { { r, segment }, false } );
        } else if( type == Type::F64 ) choices.push_back( { { 2, 1, 3, 0 }, false } );
        else return( std::nullopt );
        for( ; !HW_CEqual( *set_, HW_EMPTY ); ++set_ ) {
            for( const RegisterPlaces& c : choices ) {
                hw_reg_set wanted = HW_D_1( HW_EMPTY );
                for( const int r : c.words ) HwTurnOn( wanted, half( r, size == 1, c.upper_half ) );
                if( HwOvlap( wanted, used_ ) || !HwSubset( *set_, wanted ) ) continue;
                HwTurnOn( used_, wanted );
                return( c );
            }
        }
        return( std::nullopt );
    }

private:
    static const hw_reg_set& half( int r, bool byte, bool upper )
    {
        static const hw_reg_set kHalves[2][4] = {
            { HW_D_1( HW_AL ), HW_D_1( HW_CL ), HW_D_1( HW_DL ), HW_D_1( HW_BL ) },
            { HW_D_1( HW_AH ), HW_D_1( HW_CH ), HW_D_1( HW_DH ), HW_D_1( HW_BH ) } };
        return( byte ? kHalves[upper ? 1 : 0][r] : register_of( r ) );
    }
    const hw_reg_set* set_;
    hw_reg_set used_ = HW_D_1( HW_EMPTY );
};

class Adapter {
public:
    // `may_be_quick`: a function that is not to be optimized is made by the generator for those (codegen16/quick.hpp), else as any other.
    Adapter( FrontRun& front, SYM_HANDLE function, bool may_be_quick ) : front_( front ), function_( function ), may_be_quick_( may_be_quick ) {}

    TREEPTR run( TREEPTR tree )
    {
        about_the_function();
        for( tree = tree->left; tree != NULL; tree = tree->left ) {
            if( statement( tree ) ) {
                break;
            }
        }
        if( tree == NULL ) throw NotTaken( "no end" );
        f_.in_small_steps = own_code_flag( front_, "CB_OWN_CODE_SMALL_STEPS" );      // (to test what takes over when nothing better does)
        own::Result made = own::generate( f_ );
        if( !made.made ) throw NotTaken( made.why );
        if( !made.fault.empty() && own_code_flag( front_, "CB_OWN_CODE_WHY" ) ) {
            std::fprintf( stderr, "%s: %s\n", SymGetPtr( front_, function_ )->name, made.fault.c_str() );
        }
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
        case TY_LONG_POINTER: case TY_LONG_CODE_PTR: case TY_HUGE_POINTER: return( Type::Far );
        case TY_POINTER: return( big_data() ? Type::Far : Type::U16 );
        case TY_CODE_PTR: return( big_code() ? Type::Far : Type::U16 );
        case TY_SINGLE: return( Type::F32 );
        case TY_DOUBLE: return( Type::F64 );
        case TY_LONG_DOUBLE: return( Type::F80 );
        default: throw NotTaken( "a type of its own" );
        }
    }
    Type type_of( TYPEPTR typ )
    {
        SkipTypedefs( typ );
        switch( typ->decl_type ) {
        case TYP_VOID: return( Type::Void );
        case TYP_STRUCT: case TYP_UNION: case TYP_ARRAY: case TYP_FCOMPLEX: case TYP_DCOMPLEX: case TYP_LDCOMPLEX: throw NotTaken( "a record as a value" );
        case TYP_FUNCTION: return( big_code() ? Type::Far : Type::U16 );
        case TYP_POINTER:
            if( typ->u.p.decl_flags & FLAG_BASED ) return( Type::U16 );   // (an offset, wherever its segment comes from; is_place_in_segment: one that is no variable's value)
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
        if( flags & ( OPFLAG_FARPTR | OPFLAG_HUGEPTR ) ) return( Type::Far );
        if( flags & OPFLAG_NEARPTR ) return( Type::U16 );
        return( big_data() ? Type::Far : Type::U16 );
    }

    // A pointer whose segment moves on when its offset runs over.
    bool is_huge( TYPEPTR typ ) const
    {
        SkipTypedefs( typ );
        if( typ->decl_type != TYP_POINTER ) return( false );
        const type_modifiers flags = typ->u.p.decl_flags;
        if( flags & FLAG_HUGE ) return( true );
        TYPEPTR to = typ->object;
        if( to != NULL ) SkipTypedefs( to );
        return( IsHugeData( front_ ) && ( flags & ( FLAG_NEAR | FLAG_FAR | FLAG_BASED ) ) == 0 && ( to == NULL || to->decl_type != TYP_FUNCTION ) );
    }
    bool is_huge( op_flags flags ) const { return( ( flags & OPFLAG_HUGEPTR ) != 0 || ( IsHugeData( front_ ) && ( flags & ( OPFLAG_NEARPTR | OPFLAG_FARPTR ) ) == 0 ) ); }
    // The number a segment's distance of 64 KB is shifted left by: a name of Microsoft C's library whose address it is.
    Node* moved_huge( Node* pointer, Node* by )
    {
        if( const auto step = trees_.small_step( *by ) ) return( trees_.stepped_huge( cast( pointer, Type::Far ), *step, library_routine( "_AHINCR" ) ) );
        return( trees_.moved_huge( cast( pointer, Type::Far ), cast( by, Type::I32 ), library_routine( "_AHSHIFT" ) ) );
    }

    // How many bytes lie between two of them: a routine of Microsoft C's library tells.
    Node* huge_distance( Node* a, Node* b, Type type )
    {
        Node* n = f_.make( Op::Call, Type::I32 );
        n->a = f_.make( Op::CodeAddress, big_code() ? Type::Far : Type::U16 );
        n->a->symbol = library_routine( big_code() ? "_aFahdiff" : "_aNahdiff" );
        n->callee_pops = true;
        n->arguments = { a, b };
        return( cast( n, type ) );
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
    own::SymbolId library_variable( const char* wanted, DATA_TYPE type )
    {
        for( auto h = static_cast<pointer_uint>( front_.csym.NextSymHandle ); h > 0; --h ) {
            const auto handle = reinterpret_cast<SYM_HANDLE>( h );
            const SYMPTR sym = SymGetPtr( front_, handle );
            if( sym->name != NULL && sym->level == 0 && std::strcmp( sym->name, wanted ) == 0 ) return( symbol( handle ) );
        }
        return( symbol( SpcSymbol( front_, wanted, GetType( front_, type ), SC_EXTERN ) ) );
    }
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
        if( typ->decl_type == TYP_FLOAT ) l.is_record = true;      // (it is worked with in memory only)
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
        RegisterPlaces gives;                       // the result is there, if that is not where every other function has it
        unsigned loses = 0;                         // the registers (codegen16/machine.hpp) it does not keep though others do
        unsigned keeps = 0;                         // ... and those it keeps though others do not
        const byte_seq* code = nullptr;             // it is no function: this is done in its place
        bool interrupt = false;
        bool in_registers() const { return( fastcall || registers != nullptr ); }
    };
    class Registers {
    public:
        explicit Registers( const Convention& c ) { if( c.registers != nullptr ) named_.emplace( c.registers ); }
        std::int8_t take( Type type, bool pointer ) { return( named_ ? named_->take( type ) : fastcall_.take( type, pointer ) ); }
        bool others() const { return( named_ && named_->others() ); }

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
        // (what only switches of Open Watcom's own compiler ask for)
        if( target & ( FECALL_X86_GROW_STACK | FECALL_X86_TOUCH_STACK | FECALL_X86_PROLOG_HOOKS | FECALL_X86_EPILOG_HOOKS | FECALL_X86_THUNK_PROLOG
          | FECALL_X86_EMIT_FUNCTION_NAME ) ) throw NotTaken( "a convention of its own" );
        if( cclass & FECALL_GEN_PARMS_BY_ADDRESS ) throw NotTaken( "a call made in place" );
        const aux_info* inf = FindInfo( front_, &sym, handle );
        Convention c;
        c.code = inf->code;
        c.interrupt = ( target & FECALL_X86_INTERRUPT ) != 0;
        if( target & FECALL_X86_SPECIAL_RETURN ) {      // (where every function here has its result)
            const TYPEPTR called = function_type( handle );
            const int size = called == NULL || is_record( called->object ) ? 0 : own::size_of( type_of( called->object ) );
            if( size != 0 && !( size == 4 && HW_CEqual( inf->returns, HW_DX_AX ) ) && !( size == 2 && HW_CEqual( inf->returns, HW_AX ) ) ) {
                const hw_reg_set list[] = { inf->returns, HW_D_1( HW_EMPTY ) };
                const Type type = type_of( called->object );
                const auto places = OtherRegisters( list ).take( type, is_pointer( called->object ) );
                if( !places ) throw NotTaken( "a result in no register for it" );
                c.gives = *places;
            }
        }
        const bool cdecl_like = inf == &CdeclInfo( front_ ) || inf == front_.callinfo.DftCallConv || inf->parms == CdeclInfo( front_ ).parms;
        // (as many arguments as are given are on the stack)
        const TYPEPTR prototype = function_type( handle );
        const bool more = is_fastcall( front_, handle ) && prototype != NULL && takes_more( prototype );
        const bool fastcall = is_fastcall( front_, handle ) && !more;
        const auto loses = [&]( int r ) { return( !HwSubset( inf->save, register_of( r ) ) ); };
        // (with far data Open Watcom has every function lose DS that does not say otherwise; Microsoft's keep it)
        const bool says_exactly = c.code != nullptr || ( target & FECALL_X86_MODIFY_EXACT ) != 0;
        for( const int r : { 5, 6, 7, 11 } )
            if( loses( r ) && ( r != 11 || says_exactly ) ) c.loses |= 1u << r;
        // (the registers of its arguments are its own, unless it says exactly which it changes)
        if( !fastcall && !cdecl_like && inf->parms != NULL && ( target & FECALL_X86_MODIFY_EXACT ) == 0 )
            for( const hw_reg_set* p = inf->parms; !HW_CEqual( *p, HW_EMPTY ); ++p )
                for( const int r : { 6, 7, 11 } )
                    if( HwSubset( *p, register_of( r ) ) ) c.loses |= 1u << r;
        for( const int r : c.gives.words ) c.loses |= ( 1u << r ) & ( 1u << 6 | 1u << 7 | 1u << 11 );
        if( loses( 4 ) && handle != function_ && c.code == nullptr ) f_.loses_sp = true;
        SYM_ENTRY called_one;
        SymGet( front_, &called_one, handle );
        if( std::string_view( SymName( front_, &called_one, handle ) ) == "_alloca" ) f_.moves_stack = true;
        // (one that says only which registers it changes has the arguments of any other)
        if( !fastcall && ( !cdecl_like || ( target & FECALL_X86_MODIFY_EXACT ) != 0 ) )
            for( const int r : { 0, 1, 2, 3, 8 } )
                if( !loses( r ) ) c.keeps |= 1u << r;
        // (not the registers its result is in, whatever is said of them)
        if( const TYPEPTR called = function_type( handle ); called != NULL && !is_record( called->object ) && type_of( called->object ) != Type::Void )
            c.keeps &= own::size_of( type_of( called->object ) ) == 4 ? ~5u : ~1u;
        const bool reversed = ( cclass & FECALL_GEN_REVERSE_PARMS ) != 0, caller_pops = more || ( cclass & FECALL_GEN_CALLER_POPS ) != 0;
        far_ = ( target & FECALL_X86_FAR_CALL ) != 0;
        loads_ds_ = ( target & FECALL_X86_LOAD_DS_ON_ENTRY ) != 0;
        windows_ = ( target & FECALL_X86_PROLOG_FAT_WINDOWS ) != 0;
        c.first_to_last = fastcall || ( reversed && !more );
        c.callee_pops = fastcall || !caller_pops;
        c.fastcall = fastcall;
        if( !fastcall && !cdecl_like && !more && inf->parms != NULL && !HW_CEqual( *inf->parms, HW_EMPTY ) ) c.registers = inf->parms;
        return( c );
    }

    void about_the_function()
    {
        SYM_ENTRY sym;
        SymGet( front_, &sym, function_ );
        if( FEAttr( front_, static_cast<cg_sym_handle>( function_ ) ) & ( FE_COMMON | FE_THREAD_DATA ) ) throw NotTaken( "a function of its own kind" );
        if( sym.mods & FLAG_SAVEREGS ) f_.entry = own::Entry::SavesRegisters;
        if( FEAttr( front_, static_cast<cg_sym_handle>( function_ ) ) & FE_NAKED ) f_.entry = own::Entry::Naked;
        TYPEPTR typ = sym.sym_type;
        SkipTypedefs( typ );
        const Convention convention = convention_of( function_ );
        if( convention.interrupt ) {
            f_.entry = own::Entry::Interrupt;
            loads_ds_ = true;
        }
        gives_ = convention.gives;
        if( !gives_.words.empty() ) f_.gives_low = static_cast<std::int8_t>( gives_.words[0] );
        if( gives_.words.size() > 1 ) f_.gives_high = static_cast<std::int8_t>( gives_.words[1] );
        f_.keeps = static_cast<std::uint16_t>( convention.keeps );
        if( is_record( typ->object ) ) {
            result_size_ = static_cast<int>( SizeOfArg( front_, typ->object ) );
            how_ = how_given_back( result_size_, convention );
            result_ = how_ == RecordResult::Registers ? type_of_size( result_size_ ) : how_ == RecordResult::Place || big_data() ? Type::Far : Type::U16;
        } else {
            result_ = type_of( typ->object );
            if( own::is_float( result_ ) ) {
                float_result_ = result_;
                how_ = how_float_given_back( result_, convention );
                if( how_ != RecordResult::Registers ) result_ = how_ == RecordResult::Place || big_data() ? Type::Far : Type::U16;
            }
        }
        f_.result = result_;
        f_.floats = GetFpuFpc( front_.cvars.ProcRevision ) ? own::FloatCode::Calls : GetFpuEmu( front_.cvars.ProcRevision ) ? own::FloatCode::Emulated : own::FloatCode::Inline;
        f_.library_name = [this]( const std::string& wanted ) { return( library_routine( wanted.c_str() ) ); };
        const bool in_registers = convention.in_registers();
        // (AX, which holds an argument, is not what an exported one of these gets its DS from)
        if( in_registers && ( sym.mods & FLAG_EXPORT ) != 0 ) loads_ds_ = true;
        const auto asked = [&]( char letter ) { return( ( front_.cvars.FunctionEntries & ( 1u << ( letter - 'a' ) ) ) != 0 ); };
        bool windows_ds = true;
        if( f_.entry == own::Entry::Usual ) {
            const bool exported = ( sym.mods & FLAG_EXPORT ) != 0;
            if( asked( 'u' ) ) loads_ds_ = true;    // (every function, near ones too)
            if( far_ && !in_registers ) {
                f_.marked = asked( 'm' );
                if( asked( 'r' ) ) {    // (exported ones as with /Gw, the others with their frame alone)
                    windows_ = true;
                    windows_ds = exported;
                } else if( exported || asked( 'f' ) ) {
                    using From = own::Function::DsFrom;
                    f_.ds_from = asked( 'a' ) ? From::Ds : asked( 'd' ) ? From::DataGroup : asked( 's' ) ? From::Stack : !asked( 'g' ) ? From::Nothing : loads_ds_ ? From::Ds : From::Stack;
                    if( f_.ds_from != From::Nothing ) loads_ds_ = false;
                }
            }
        }
        const bool own_segment = f_.ds_from == own::Function::DsFrom::Ds || f_.ds_from == own::Function::DsFrom::DataGroup;
        f_.takes_ds = windows_ds;
        f_.keeps_frame = ( front_.cvars.TargetSwitches & ( CGSW_X86_WINDOWS | CGSW_X86_NEED_STACK_FRAME ) ) != 0;
        f_.far_code = far_;
        f_.far_routines = big_code();
        f_.load_ds = loads_ds_;
        f_.floating_stack = loads_ds_ || own_segment || ( front_.cvars.TargetSwitches & CGSW_X86_FLOATING_SS ) != 0;   // (-zu)
        if( loads_ds_ || own_segment ) f_.data_segment = name( { own::ObjectName::Kind::DataGroup, nullptr, nullptr, 0 } );
        if( sym.flags & SYM_CHECK_STACK ) {
            f_.check_by_cx = convention.in_registers();
            f_.stack_check = library_routine( f_.check_by_cx ? ( big_code() ? "_aFrchkstk" : "_aNrchkstk" ) : big_code() ? "_aFchkstk" : "_aNchkstk" );
        }
        f_.windows_entry = windows_ || ( far_ && !in_registers && ( front_.cvars.TargetSwitches & CGSW_X86_WINDOWS ) != 0 );
        f_.quick = may_be_quick_ && ( front_.cvars.GenSwitches & CGSW_GEN_NO_OPTIMIZATION ) != 0;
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
        if( how_ == RecordResult::Place ) {     // (its near address in the stack's segment, pushed last)
            own::Local l;
            l.size = 2;
            l.type = Type::U16;
            l.parameter = true;
            f_.locals.push_back( l );
            result_place_ = static_cast<int>( f_.locals.size() ) - 1;
            at = 2;
        }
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
            if( in_registers && !is_record( p.sym_type ) ) f_.locals[static_cast<std::size_t>( n )].passed = registers.take( type_of( p.sym_type ), is_pointer( p.sym_type ) );
        }
        if( registers.others() ) {
            for( const SYM_HANDLE h : parms ) f_.locals[static_cast<std::size_t>( locals_.at( h ) )].passed = -1;
            OtherRegisters others( convention.registers );
            std::vector<SYM_HANDLE> on_stack;
            for( const SYM_HANDLE h : parms )
                if( !arrives_in( h, others ) ) on_stack.push_back( h );
            parms = std::move( on_stack );
        }
        // (they are put away before anything else is done: DS is loaded through AX, and the stack is checked by way of a register)
        if( registers.others() || ( in_registers && loads_ds_ ) || f_.keeps != 0 ) f_.stack_check = 0;
        // (... and what an interrupt function writes in its parameters is what the registers have after it)
        const bool written_back = f_.entry == own::Entry::Interrupt;
        for( own::Local& l : f_.locals )
            if( ( in_registers && loads_ds_ && l.passed >= 0 ) || written_back ) l.is_volatile = true;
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

    // A parameter that comes in any registers: their words are put away, and it is made of them. False: it comes on the stack.
    bool arrives_in( SYM_HANDLE handle, OtherRegisters& registers )
    {
        SYM_ENTRY p;
        SymGet( front_, &p, handle );
        if( is_record( p.sym_type ) ) return( false );
        const auto places = registers.take( type_of( p.sym_type ), is_pointer( p.sym_type ) );
        if( !places ) return( false );
        const int to = local( handle, p );
        const bool byte = f_.locals[static_cast<std::size_t>( to )].size == 1;
        for( std::size_t i = 0; i < places->words.size(); ++i ) {
            int& from = arriving_[places->words[i]];
            if( from == 0 ) {
                own::Local l;
                l.type = Type::U16;
                l.parameter = true;
                l.is_volatile = true;
                l.passed = places->words[i];
                f_.locals.push_back( l );
                from = static_cast<int>( f_.locals.size() );
            }
            Node* value = load( address_of_local( from - 1, 0 ), Type::U16, true );
            if( places->upper_half ) value = make( Op::Shr, Type::U16, value, f_.constant( Type::U16, 8 ) );
            const Type type = byte ? Type::U8 : Type::U16;
            value_step( own::Step::Kind::Evaluate, trees_.store( address_of_local( to, static_cast<int>( i ) * 2 ), type, cast( value, type ) ) );
        }
        return( true );
    }
    Node* address_of_local( int number, int by )
    {
        Node* n = f_.make( Op::LocalAddress, Type::U16 );
        n->local = number;
        n->value = by;
        return( n );
    }
    // Arguments that go into any registers: the words of them, each with its register, after those on the stack.
    void put_in_registers( Node& call, const hw_reg_set* list, const std::vector<bool>& pointers )
    {
        OtherRegisters registers( list );
        std::vector<Node*> on_stack;
        std::map<int, Node*> words;
        const auto put = [&]( int r, Node* v ) {
            Node*& w = words[r];
            w = w == nullptr ? v : make( Op::Or, Type::U16, w, v );
        };
        for( std::size_t i = 0; i < call.arguments.size(); ++i ) {
            Node* a = call.arguments[i];
            const auto places = a->op == Op::Record ? std::nullopt : registers.take( a->type, pointers[i] );
            if( !places ) {
                on_stack.push_back( a );
                continue;
            }
            const std::vector<int>& to = places->words;
            if( own::size_of( a->type ) == 1 ) {
                Node* v = cast( cast( a, Type::U8 ), Type::U16 );
                put( to[0], places->upper_half ? make( Op::Shl, Type::U16, v, f_.constant( Type::U16, 8 ) ) : v );
            } else if( to.size() == 1 ) put( to[0], cast( a, Type::U16 ) );
            else {      // (its words are read from a variable)
                Node* const place = trees_.variable( a->type );
                before_call_ = trees_.after( before_call_, trees_.store( place, a->type, a ) );
                for( std::size_t k = 0; k < to.size(); ++k ) put( to[k], load( address_of_local( place->local, static_cast<int>( k ) * 2 ), Type::U16, false ) );
            }
        }
        call.arguments = on_stack;
        call.registers.assign( on_stack.size(), -1 );
        for( const auto& [r, v] : words ) {
            call.arguments.push_back( v );
            call.registers.push_back( static_cast<std::int8_t>( r ) );
        }
        call.by_stack = true;
    }
    // The bytes of an assembly statement or of a #pragma aux, with what there is to be filled in.
    std::shared_ptr<const own::InlineCode> inline_code( const byte_seq& seq )
    {
        own::InlineCode code;
        const byte* p = seq.data;
        const byte* const end = p + seq.length;
        const auto word = [&] {
            code.bytes.push_back( 0 );
            code.bytes.push_back( 0 );
        };
        while( p < end ) {
            if( !seq.relocs || *p != FLOATING_FIXUP_BYTE ) {
                code.bytes.push_back( *p++ );
                continue;
            }
            const byte kind = p[1];
            if( kind == FLOATING_FIXUP_BYTE ) {
                code.bytes.push_back( kind );
                p += 2;
                continue;
            }
            p += 2;
            own::Fixup f;
            f.at = static_cast<std::uint32_t>( code.bytes.size() );
            if( kind != FIX_SYM_OFFSET && kind != FIX_SYM_SEGMENT && kind != FIX_SYM_RELOFF ) {
                f.kind = own::Fixup::Kind::Emulator;
                f.plus = kind == FIX_FPP_WAIT ? own::Fixup::kWaits : kind == FIX_FPP_ES ? 8 : kind == FIX_FPP_CS ? 9 : kind == FIX_FPP_SS ? 10 : kind == FIX_FPP_DS ? 11 : 0;
                if( f_.floats == own::FloatCode::Emulated ) code.fixups.push_back( f );
                continue;
            }
            BYTE_SEQ_SYM of;
            BYTE_SEQ_OFF by;
            std::memcpy( &of, p, sizeof( of ) );
            p += sizeof( of );
            std::memcpy( &by, p, sizeof( by ) );
            p += sizeof( by );
            const SYM_HANDLE handle = static_cast<SYM_HANDLE>( of );
            SYM_ENTRY sym;
            SymGet( front_, &sym, handle );
            word();
            if( ( sym.flags & SYM_FUNCTION ) == 0 && ( is_automatic( sym ) || locals_.count( handle ) != 0 ) ) {
                if( kind != FIX_SYM_OFFSET ) throw NotTaken( "the segment of a variable of the frame in assembly" );
                const int number = local( handle, sym );
                f_.locals[static_cast<std::size_t>( number )].is_volatile = true;
                code.in_frame.push_back( { f.at, number, static_cast<std::int32_t>( by ) } );
                f_.keeps_frame = true;
                continue;
            }
            f.kind = kind == FIX_SYM_OFFSET ? own::Fixup::Kind::Offset : kind == FIX_SYM_SEGMENT ? own::Fixup::Kind::Segment : own::Fixup::Kind::NearCall;
            f.symbol = symbol( handle );
            f.plus = static_cast<std::int32_t>( by );
            code.fixups.push_back( f );
        }
        return( std::make_shared<const own::InlineCode>( std::move( code ) ) );
    }

    // --- records ---
    static bool is_record( TYPEPTR typ )
    {
        SkipTypedefs( typ );
        return( typ->decl_type == TYP_STRUCT || typ->decl_type == TYP_UNION );
    }
    // How a function gives back a record. In registers: one of 1, 2 or 4 bytes, as a number, but a pascal function's. In storage of the
    // function's own, whose address it gives. Or in a place of the caller's, whose near address in the stack's segment is pushed last.
    enum class RecordResult : std::uint8_t { None, Registers, Storage, Place };
    static RecordResult how_given_back( int size, const Convention& c )
    {
        if( c.callee_pops && !c.in_registers() ) return( RecordResult::Place );
        if( size == 1 || size == 2 || size == 4 ) return( RecordResult::Registers );
        return( c.callee_pops ? RecordResult::Place : RecordResult::Storage );
    }
    // A floating value: on the 8087's stack (Registers), in the library's variable _fac, or in the caller's place.
    static RecordResult how_float_given_back( Type type, const Convention& c )
    {
        if( c.callee_pops && !c.in_registers() ) return( RecordResult::Place );
        return( c.in_registers() || type == Type::F80 ? RecordResult::Registers : RecordResult::Storage );
    }
    void give_back_float( Node* value )
    {
        value = cast( value, float_result_ );
        if( how_ == RecordResult::Registers ) {
            value_step( own::Step::Kind::Return, value );
            return;
        }
        const auto to = [&]() -> Node* {
            if( how_ == RecordResult::Place ) return( caller_place() );
            Node* n = f_.make( Op::GlobalAddress, Type::U16 );
            n->symbol = library_variable( "_fac", TYP_DOUBLE );
            return( cast( n, result_ ) );
        };
        value_step( own::Step::Kind::Evaluate, trees_.store( to(), float_result_, value ) );
        value_step( own::Step::Kind::Return, to() );
    }
    // Where the caller wants what the function gives back.
    Node* caller_place()
    {
        Node* place = f_.make( Op::LocalAddress, Type::U16 );
        place->local = result_place_;
        Node* segment = f_.make( Op::SegmentRegister, Type::U16 );
        segment->value = kSS;
        return( make( Op::MakeFar, Type::Far, segment, load( place, Type::U16, false ) ) );
    }
    static Type type_of_size( int bytes ) { return( bytes >= 4 ? Type::I32 : bytes >= 2 ? Type::U16 : Type::U8 ); }
    // The function's own storage for the record it gives back.
    Node* storage()
    {
        if( storage_ == NULL ) {
            storage_ = BENewBack( *front_.back, NULL );
            const segment_id before = BESetSeg( *front_.back, SEG_BSS );
            DGLabel( *front_.back, storage_ );
            DGUBytes( *front_.back, static_cast<unsigned>( ( result_size_ + 1 ) & ~1 ) );
            BESetSeg( *front_.back, before );
        }
        Node* n = f_.make( Op::GlobalAddress, Type::U16 );
        n->symbol = name( { own::ObjectName::Kind::Text, nullptr, storage_, SEG_BSS } );
        return( n );
    }
    Node* copied( Node* to, Node* from, int size )
    {
        Node* first = nullptr;
        to = record_place( to, first );
        from = record_place( from, first );
        Node* n = make( Op::Copy, Type::Void, to, from );
        n->value = size;
        return( trees_.after( first, n ) );
    }
    void give_back_record( TREEPTR t )
    {
        Node* first = nullptr;
        bool whole = false;
        Node* from = record_place( record_address( t, whole ), first );
        if( how_ == RecordResult::Registers ) {
            value_step( own::Step::Kind::Return, trees_.after( first, load( from, result_, false ) ) );
            return;
        }
        const auto to = [&]() -> Node* {
            return( how_ == RecordResult::Storage ? cast( storage(), result_ ) : caller_place() );
        };
        Node* copy = nullptr;
        if( result_size_ == 1 || result_size_ == 2 || result_size_ == 4 ) {
            const Type type = type_of_size( result_size_ );
            copy = make( Op::Assign, type, to(), load( from, type, false ) );
        } else copy = copied( how_ == RecordResult::Storage ? storage() : to(), from, result_size_ );
        value_step( own::Step::Kind::Evaluate, trees_.after( first, copy ) );
        value_step( own::Step::Kind::Return, to() );
    }
    // Where the record is that a call gives.
    Node* record_of_call( TREEPTR t )
    {
        const int size = static_cast<int>( SizeOfArg( front_, t->op.u2.result_type ) );
        RecordResult how = RecordResult::None;
        Node* place = nullptr;
        Node* n = call( t, true, size, &how, &place );
        if( how == RecordResult::Storage ) return( n );
        if( how == RecordResult::Registers ) {
            place = trees_.record_variable( size );
            n = make( Op::Assign, n->type, place, n );
        }
        Node* where = f_.make( Op::LocalAddress, Type::U16 );
        where->local = place->local;
        return( make( Op::Comma, Type::U16, n, where ) );
    }

    // A record that is no place of its own: what a choice, an assignment or a call gives.
    static bool is_made_record( TREEPTR t )
    {
        while( t->op.opr == OPR_NOP && ( t->left != NULL ) != ( t->right != NULL ) ) t = t->left != NULL ? t->left : t->right;
        return( ( t->op.opr == OPR_QUESTION || t->op.opr == OPR_COMMA || t->op.opr == OPR_EQUALS || t->op.opr == OPR_CALL ) && is_record( t->op.u2.result_type ) );
    }
    // An address that nothing has to be called for, or chosen.
    Node* record_place( Node* address, Node*& first )
    {
        address = trees_.without_comma( address, first );
        return( changes( address ) || address->op == Op::Choose ? trees_.kept( address, first ) : address );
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
            bool left_whole = false;
            Node* a = is_made_record( t->left ) ? record_address( t->left, left_whole ) : expr( t->left );
            return( member_address( t, a ) );
        }
        case OPR_INDEX:
            return( element_address( t ) );
        case OPR_CALL: return( record_of_call( t ) );
        case OPR_COMMA: {
            Node* first = expr( t->left );
            Node* second = record_address( t->right, whole );
            whole = false;
            return( make( Op::Comma, second->type, first, second ) );
        }
        case OPR_EQUALS: {      // (what it was given, where it is now)
            bool from_whole = false;
            Node* first = nullptr;
            Node* to = trees_.steady( trees_.without_comma( record_address( t->left, whole ), first ), first );
            Node* from = record_address( t->right, from_whole );
            first = trees_.after( first, record_put( t, to, whole, from, from_whole ) );
            whole = false;
            Node* again = trees_.clone( to );
            return( make( Op::Comma, again->type, first, again ) );
        }
        case OPR_QUESTION: {
            if( t->right == NULL || t->right->op.opr != OPR_COLON ) throw NotTaken( "a choice of another form" );
            Node* a = test( expr( t->left ) );
            Node* b = record_address( t->right->left, whole );
            Node* c = record_address( t->right->right, whole );
            whole = false;
            // (one of the two may be in the stack's segment, or both somewhere else)
            if( b->type == Type::Far || c->type == Type::Far || ( f_.floating_stack && ( starts_in_frame( b ) || starts_in_frame( c ) ) ) ) {
                b = cast( b, Type::Far );
                c = cast( c, Type::Far );
            }
            Node* n = make( Op::Choose, b->type, a, b );
            n->c = c;
            return( n );
        }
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
        bool whole_to = false, whole_from = false;
        Node* to = record_address( t->left, whole_to );
        // (one that a call gives in registers is a number)
        TREEPTR right = t->right;
        while( right->op.opr == OPR_NOP ) right = only( right );
        if( right->op.opr == OPR_CALL && to->op != Op::Comma ) {
            const int size = static_cast<int>( SizeOfArg( front_, t->op.u2.result_type ) );
            RecordResult how = RecordResult::None;
            Node* place = nullptr;
            Node* n = call( right, true, size, &how, &place );
            if( how == RecordResult::Registers ) return( make( Op::Assign, n->type, to, n ) );
            if( how == RecordResult::Storage ) return( record_put( t, to, whole_to, n, false ) );
            Node* where = f_.make( Op::LocalAddress, Type::U16 );
            where->local = place->local;
            return( trees_.after( n, record_put( t, to, whole_to, where, false ) ) );
        }
        Node* from = record_address( t->right, whole_from );
        return( record_put( t, to, whole_to, from, whole_from ) );
    }
    // The record at `from` put at `to`, as the assignment `t` has it.
    Node* record_put( TREEPTR t, Node* to, bool whole_to, Node* from, bool whole_from )
    {
        Node* first = nullptr;
        const auto size = SizeOfArg( front_, t->op.u2.result_type );
        // (what is moved as a number needs each address once)
        const auto simple = []( const Node* n ) { return( n->op != Op::Comma && n->op != Op::Choose ); };
        if( ( size != 1 && size != 2 && size != 4 ) || !simple( to ) || !simple( from ) ) {
            to = record_place( to, first );
            from = record_place( from, first );
        }
        Node* put = record_moved( t, to, whole_to, from, whole_from );
        return( trees_.after( first, put ) );
    }
    Node* record_moved( TREEPTR t, Node* to, bool whole_to, Node* from, bool whole_from )
    {
        const int size = static_cast<int>( SizeOfArg( front_, t->op.u2.result_type ) );
        const bool is_volatile = ( t->op.flags & OPFLAG_VOLATILE ) != 0;
        const auto assigned = [&]( Type type, Node* at, Node* source ) {
            Node* n = make( Op::Assign, type, at, load( source, type, is_volatile ) );
            n->is_volatile = is_volatile;
            return( n );
        };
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
        Node* first = nullptr;
        Node* from = record_place( record_address( parm->right, whole ), first );
        const bool is_volatile = ( parm->right->op.flags & OPFLAG_VOLATILE ) != 0;
        // one of a byte or a word is that number
        if( size <= 2 ) return( trees_.after( first, load( from, size == 1 ? Type::U8 : Type::U16, is_volatile ) ) );
        // (what is to be done for it is done where it stands among the arguments: Microsoft C 8 works them out in the order it pushes them)
        Node* n = make( Op::Record, Type::Void, trees_.after( first, from ) );
        n->value = size;
        n->is_volatile = is_volatile;
        return( n );
    }
    // ... of a member of the record at `a`; or, as the front end has it, of an element of an array by a number, which a huge one has in a later segment.
    Node* member_address( TREEPTR t, Node* a )
    {
        Node* const by = expr( t->right );
        if( by->op == Op::Constant && by->value > 0xFFFF && is_huge( t->op.flags ) ) return( moved_huge( a, by ) );
        return( add_to_address( a, by ) );
    }
    // The address of an element of an array.
    Node* element_address( TREEPTR t )
    {
        Node* a = expr( t->left );
        const int size = static_cast<int>( SizeOfArg( front_, t->op.u2.result_type ) );
        if( is_huge( t->op.flags ) ) {
            Node* far = cast( expr( t->right ), Type::I32 );
            if( size != 1 ) far = make( Op::Mul, Type::I32, far, f_.constant( Type::I32, size ) );
            return( moved_huge( a, far ) );
        }
        Node* by = cast( expr( t->right ), Type::I16 );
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
        if( n->op == Op::Comma ) return( starts_in_frame( n->b ) );
        if( n->op == Op::Choose ) return( starts_in_frame( n->b ) || starts_in_frame( n->c ) );
        // (made far and near again, it is the same address)
        if( n->op == Op::Cast && own::size_of( n->type ) == 2 && own::size_of( n->a->type ) >= 2 ) return( starts_in_frame( n->a->op == Op::MakeFar ? n->a->b : n->a ) );
        return( ( ( n->op == Op::Add || n->op == Op::Sub ) && starts_in_frame( n->a ) ) || ( n->op == Op::Add && starts_in_frame( n->b ) ) );
    }
    Node* cast( Node* n, Type type )
    {
        if( type == Type::Void || n->type == type ) return( n );
        if( n->type == Type::Void ) throw NotTaken( "the value of nothing" );
        if( type == Type::Far && n->op == Op::Comma ) return( trees_.after( n->a, cast( n->b, type ) ) );
        if( type == Type::Far && own::size_of( n->type ) < 4 ) {
            if( n->op == Op::Constant ) return( f_.constant( Type::Far, own_zero_extended( n ) ) );
            Node* segment = f_.make( Op::SegmentRegister, Type::U16 );
            segment->value = n->op == Op::CodeAddress ? kCS : starts_in_frame( n ) ? kSS : kDS;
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
        Node* first = nullptr;
        address = trees_.without_comma( address, first );
        return( trees_.after( first, trees_.load( address, type, is_volatile ) ) );
    }
    // What an lvalue operator gives: its address, or what is there.
    Node* lvalue( const OPNODE& op, Node* address )
    {
        pointer_type( op.flags );
        if( ( op.flags & OPFLAG_RVALUE ) == 0 ) return( address );
        if( const auto bits = bit_field( op.u2.result_type ) ) {
            Node* first = nullptr;
            address = trees_.without_comma( address, first );
            return( trees_.after( first, trees_.field( address, *bits, ( op.flags & OPFLAG_VOLATILE ) != 0 ) ) );
        }
        return( load( address, type_of( op.u2.result_type ), ( op.flags & OPFLAG_VOLATILE ) != 0 ) );
    }
    std::optional<own::BitField> bit_field( TYPEPTR typ ) const
    {
        if( typ->decl_type != TYP_FIELD && typ->decl_type != TYP_UFIELD ) return( std::nullopt );
        const Type unit = type_of_kind( CGenType( front_, typ ) );
        const int width = typ->u.f.field_type == TYP_BOOL ? 1 : typ->u.f.field_width;
        return( own::BitField{ unit, typ->u.f.field_start, width, typ->decl_type == TYP_FIELD && own::is_signed( unit ) } );
    }
    // The bit field that is assigned to, if it is one.
    std::optional<own::BitField> bit_field_at( TREEPTR t ) const
    {
        while( t->op.opr == OPR_NOP && ( t->left != NULL ) != ( t->right != NULL ) ) t = t->left != NULL ? t->left : t->right;
        if( t->op.opr != OPR_DOT && t->op.opr != OPR_ARROW ) return( std::nullopt );
        return( bit_field( t->op.u2.result_type ) );
    }
    Node* add_to_address( Node* address, Node* by )
    {
        if( address->op == Op::Comma ) {
            Node* first = nullptr;
            address = trees_.without_comma( address, first );
            return( trees_.after( first, add_to_address( address, by ) ) );
        }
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
        if( sym.flags & SYM_FUNCTION ) {
            FindInfo( front_, &sym, handle );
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
        const bool in_segment = ( sym.mods & FLAG_BASED ) != 0 && sym.u.var.segid != SEG_NULL;     // (as a far variable)
        // (a variable of a large model in a segment of its own, /Gt and the huge model, is far as well)
        const bool far = in_segment || ( sym.mods & ( FLAG_FAR | FLAG_HUGE ) ) != 0;
        Node* n = f_.make( Op::GlobalAddress, far ? Type::Far : Type::U16 );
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
        if( own::is_float( type ) || own::is_float( by->type ) ) {
            const Type wide = wider_float( type, by->type );
            return( changed( op, address, old_value, [&]( Node* now ) { return( cast( make( binary, wide, cast( now, wide ), cast( by, wide ) ), type ) ); } ) );
        }
        const Type left = grown( type ), right = grown( by->type );
        const Type wide = shifts || own::size_of( left ) > own::size_of( right ) || ( own::size_of( left ) == own::size_of( right ) && !own::is_signed( left ) ) ? left : right;
        if( works_on_low_bits( binary ) || binary == Op::Shr || ( own::size_of( type ) == 4 && type == wide ) ) {
            if( type == Type::Far && binary != Op::Add && binary != Op::Sub )
                return( changed( op, address, old_value, [&]( Node* now ) { return( cast( make( binary, Type::U32, cast( now, Type::U32 ), cast( by, Type::U32 ) ), Type::Far ) ); } ) );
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
        if( old_value || changes( address ) || ( op.flags & OPFLAG_VOLATILE ) ) return( changed( op, address, old_value, [&]( Node* now ) { return( cast( make( binary, wide, cast( now, wide ), cast( by, shifts ? Type::U16 : wide ) ), type ) ); } ) );

        Node* value = make( binary, wide, cast( load( address, type, false ), wide ), cast( by, shifts ? Type::U16 : wide ) );
        value->in_place = true;
        return( make( Op::Assign, type, address, cast( value, type ) ) );
    }
    // Of two types that are not both whole numbers.
    static Type wider_float( Type a, Type b )
    {
        if( !own::is_float( a ) ) return( b );
        return( !own::is_float( b ) || own::size_of( a ) > own::size_of( b ) ? a : b );
    }
    // Whether it is not 0: a floating value has no operator for that.
    Node* test( Node* value )
    {
        if( !own::is_float( value->type ) ) return( value );
        Node* n = make( Op::Compare, Type::I16, value, float_number( value->type, "0.0" ) );
        n->relation = own::Relation::NotEqual;
        return( n );
    }
    // A floating number: 0 and 1 the 8087 has itself, any other is among the module's constants.
    Node* float_number( Type type, const char* text )
    {
        const double v = std::strtod( text, nullptr );
        if( f_.floats != own::FloatCode::Calls && ( v == 1.0 || ( v == 0.0 && !std::signbit( v ) ) ) ) return( f_.constant( type, static_cast<std::int32_t>( v ) ) );
        BACK_HANDLE& label = float_labels_[{ type, text }];
        if( label == NULL ) {
            label = BENewBack( *front_.back, NULL );
            const segment_id before = BESetSeg( *front_.back, SEG_CONST );
            DGLabel( *front_.back, label );
            DGFloat( *front_.back, text, type == Type::F32 ? TY_SINGLE : type == Type::F64 ? TY_DOUBLE : TY_LONG_DOUBLE );
            BESetSeg( *front_.back, before );
        }
        Node* n = f_.make( Op::GlobalAddress, Type::U16 );
        n->symbol = name( { own::ObjectName::Kind::Text, nullptr, label, SEG_CONST } );
        return( trees_.load( n, type ) );
    }
    // A function of the mathematics that takes and gives its values on the 8087's stack.
    Node* mathematics( const OPNODE& op, Node* a, Node* b )
    {
        a = cast( a, Type::F64 );
        const char* wanted = nullptr;
        switch( static_cast<cg_op>( op.u1.mathfunc ) ) {
        case O_FABS: return( make( Op::Absolute, Type::F64, a ) );
        case O_LOG: wanted = "log"; break;
        case O_COS: wanted = "cos"; break;
        case O_SIN: wanted = "sin"; break;
        case O_TAN: wanted = "tan"; break;
        case O_SQRT: wanted = "sqrt"; break;
        case O_POW: wanted = "pow"; break;
        case O_ATAN2: wanted = "atan2"; break;
        case O_FMOD: wanted = "fmod"; break;
        case O_ACOS: wanted = "acos"; break;
        case O_ASIN: wanted = "asin"; break;
        case O_ATAN: wanted = "atan"; break;
        case O_COSH: wanted = "cosh"; break;
        case O_EXP: wanted = "exp"; break;
        case O_LOG10: wanted = "log10"; break;
        case O_SINH: wanted = "sinh"; break;
        case O_TANH: wanted = "tanh"; break;
        default: throw NotTaken( "a function of the mathematics" );
        }
        Node* n = f_.make( Op::Call, Type::F64 );
        n->on_float_stack = true;
        n->a = f_.make( Op::CodeAddress, big_code() ? Type::Far : Type::U16 );
        n->a->symbol = library_routine( ( std::string( big_code() ? "_aFCI" : "_aNCI" ) + wanted ).c_str() );
        n->arguments.push_back( a );
        if( b != nullptr ) n->arguments.push_back( cast( b, Type::F64 ) );
        return( n );
    }

    // What is at the address read, worked on and put back; its value is the old or the new one.
    template <class Work>
    Node* changed( const OPNODE& op, Node* address, bool old_value, const Work& work )
    {
        const bool is_volatile = ( op.flags & OPFLAG_VOLATILE ) != 0;
        const Type type = type_of( op.u2.result_type );
        Node* first = nullptr;
        address = trees_.steady( trees_.without_comma( address, first ), first );
        Node* now = trees_.load( trees_.clone( address ), type, is_volatile );
        if( old_value ) now = trees_.kept( now, first );
        Node* put = trees_.store( address, type, work( now ), is_volatile );
        if( !old_value ) return( trees_.after( first, put ) );
        return( trees_.after( trees_.after( first, put ), trees_.clone( now ) ) );
    }
    // A bit field changed by an operator.
    Node* field_changed( const own::BitField& at, const OPNODE& op, Op binary, Node* address, Node* by, bool old_value )
    {
        const bool is_volatile = ( op.flags & OPFLAG_VOLATILE ) != 0, shifts = binary == Op::Shl || binary == Op::Shr;
        Node* first = nullptr;
        address = trees_.steady( trees_.without_comma( address, first ), first );
        Node* now = trees_.field( trees_.clone( address ), at, is_volatile );
        if( old_value ) now = trees_.kept( now, first );
        // (a field narrower than an int is an int)
        const Type own_type = own::size_of( now->type ) == 2 && at.width < 16 ? Type::I16 : now->type;
        const Type right = own::size_of( by->type ) < 2 ? Type::I16 : by->type;
        const Type wide = own::is_float( by->type ) ? by->type : shifts || own::size_of( own_type ) > own::size_of( right ) || ( own::size_of( own_type ) == own::size_of( right ) && !own::is_signed( own_type ) ) ? own_type : right;
        Node* value = make( binary, wide, cast( now, wide ), cast( by, shifts ? Type::U16 : wide ) );
        Node* put = trees_.put_field( address, at, value, is_volatile );
        if( !old_value ) return( trees_.after( first, put ) );
        return( trees_.after( trees_.after( first, put ), trees_.clone( now ) ) );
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
        case OPR_PUSHFLOAT: {
            FLOATVAL* const number = op.u2.float_value;
            const std::string text = number->len != 0 ? number->string : ftoa( front_, number );
            switch( op.u1.const_type ) {
            case TYP_FLOAT: return( float_number( Type::F32, text.c_str() ) );
            case TYP_DOUBLE: return( float_number( Type::F64, text.c_str() ) );
            case TYP_LONG_DOUBLE: return( float_number( Type::F80, text.c_str() ) );
            default: throw NotTaken( "a number of another kind" );
            }
        }
        case OPR_MATHFUNC: return( mathematics( op, expr( only( t ) ), nullptr ) );
        case OPR_MATHFUNC2: {
            Node* a = expr( t->left );
            return( mathematics( op, a, expr( t->right ) ) );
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
            Emit1String( front_, text );
            if( text->flags & STRLIT_CONST ) {      // (among the code)
                Node* segment = f_.make( Op::SegmentRegister, Type::U16 );
                segment->value = kCS;
                Node* offset = f_.make( Op::GlobalAddress, Type::U16 );
                offset->symbol = name( { own::ObjectName::Kind::Text, nullptr, text->back_handle, StringSegment( front_, text ) } );
                return( make( Op::MakeFar, Type::Far, segment, offset ) );
            }
            Node* n = f_.make( Op::GlobalAddress, ( text->flags & STRLIT_FAR ) ? Type::Far : Type::U16 );
            n->symbol = name( { own::ObjectName::Kind::Text, nullptr, text->back_handle, StringSegment( front_, text ) } );
            return( n );
        }
        case OPR_PUSHSEG: {
            const SYM_HANDLE h = op.u2.sym_handle;
            if( h == SYM_NULL ) return( f_.constant( Type::U16, 0 ) );
            if( h == front_.cvars.Sym_CS || h == front_.cvars.Sym_SS ) {
                Node* n = f_.make( Op::SegmentRegister, Type::U16 );
                n->value = h == front_.cvars.Sym_CS ? kCS : kSS;
                return( n );
            }
            Node* n = f_.make( Op::SegmentOf, Type::U16 );
            n->symbol = symbol( h );
            return( n );
        }
        case OPR_NEG: { const Type type = type_of( op.u2.result_type ); return( make( Op::Negate, type, cast( expr( only( t ) ), type ) ) ); }
        case OPR_COM: { const Type type = type_of( op.u2.result_type ); return( make( Op::Complement, type, cast( expr( only( t ) ), type ) ) ); }
        case OPR_NOT: return( make( Op::Not, Type::I16, test( expr( only( t ) ) ) ) );
        case OPR_ADDROF: case OPR_NOP: return( expr( only( t ) ) );
        case OPR_ADD: case OPR_SUB: case OPR_MUL: case OPR_DIV: case OPR_MOD: case OPR_OR: case OPR_AND: case OPR_XOR: case OPR_RSHIFT: case OPR_LSHIFT: {
            const Type type = is_place_in_segment( op.u2.result_type ) ? Type::Far : type_of( op.u2.result_type );
            const Op binary = *binary_of( op.opr );
            const bool shifts = binary == Op::Shl || binary == Op::Shr;
            Node* a = expr( t->left );
            Node* b = expr( t->right );
            if( binary == Op::Sub && own::size_of( type ) == 4 && type != Type::Far && a->type == Type::Far && b->type == Type::Far ) return( huge_distance( a, b, type ) );
            if( type == Type::Far && ( binary == Op::Add || binary == Op::Sub ) && is_huge( op.u2.result_type ) ) {
                if( a->type != Type::Far && b->type == Type::Far && binary == Op::Add ) std::swap( a, b );
                b = cast( b, Type::I32 );
                return( moved_huge( a, binary == Op::Sub ? make( Op::Negate, Type::I32, b ) : b ) );
            }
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
            const bool of_order = n->relation != own::Relation::Equal && n->relation != own::Relation::NotEqual;
            if( type == Type::Far && of_order && is_huge( op.u2.compare_type ) ) {     // (the segments' order, then the offsets')
                n->a = cast( n->a, Type::U32 );
                n->b = cast( n->b, Type::U32 );
            } else if( type == Type::Far && of_order ) {     // (their offsets' order)
                const auto offset = [&]( Node* p ) { return( p->op == Op::Load ? load( p->a, Type::U16, p->is_volatile ) : cast( p, Type::U16 ) ); };
                n->a = offset( n->a );
                n->b = offset( n->b );
            }
            return( n );
        }
        case OPR_OR_OR: return( make( Op::OrOr, Type::I16, test( expr( t->left ) ), test( expr( t->right ) ) ) );
        case OPR_AND_AND: return( make( Op::AndAnd, Type::I16, test( expr( t->left ) ), test( expr( t->right ) ) ) );
        case OPR_QUESTION: {
            bool whole = false;
            if( is_record( op.u2.result_type ) ) return( record_address( t, whole ) );
            const Type type = type_of( op.u2.result_type );
            if( t->right == NULL || t->right->op.opr != OPR_COLON ) throw NotTaken( "a choice of another form" );
            Node* n = make( Op::Choose, type, test( expr( t->left ) ), cast( expr( t->right->left ), type ) );
            n->c = cast( expr( t->right->right ), type );
            return( n );
        }
        case OPR_COMMA: {
            bool whole = false;
            if( is_record( op.u2.result_type ) ) return( record_address( t, whole ) );
            const Type type = type_of( op.u2.result_type );
            Node* a = expr( t->left );
            Node* b = expr( t->right );
            return( make( Op::Comma, type == Type::Void ? b->type : type, a, cast( b, type ) ) );
        }
        case OPR_EQUALS: {
            if( is_record( op.u2.result_type ) ) return( record_assignment( t ) );
            const Type type = type_of( op.u2.result_type );
            Node* a = expr( t->left );
            if( const auto bits = bit_field_at( t->left ) ) {
                Node* first = nullptr;
                a = trees_.without_comma( a, first );
                return( trees_.after( first, trees_.put_field( a, *bits, expr( t->right ), ( op.flags & OPFLAG_VOLATILE ) != 0 ) ) );
            }
            if( a->op == Op::Comma ) {
                Node* first = nullptr;
                a = trees_.without_comma( a, first );
                return( trees_.after( first, trees_.store( a, type, cast( expr( t->right ), type ), ( op.flags & OPFLAG_VOLATILE ) != 0 ) ) );
            }
            if( Node* const place = place_at_entry( a ) ) a = place;
            Node* n = make( Op::Assign, type, a, cast( expr( t->right ), type ) );
            n->is_volatile = ( op.flags & OPFLAG_VOLATILE ) != 0;
            return( n );
        }
        case OPR_OR_EQUAL: case OPR_AND_EQUAL: case OPR_XOR_EQUAL: case OPR_RSHIFT_EQUAL: case OPR_LSHIFT_EQUAL: case OPR_PLUS_EQUAL: case OPR_MINUS_EQUAL:
        case OPR_TIMES_EQUAL: case OPR_DIV_EQUAL: case OPR_MOD_EQUAL: case OPR_POSTINC: case OPR_POSTDEC: {
            Node* a = expr( t->left );
            Node* b = expr( t->right );
            const Op binary = *binary_of( op.opr );
            const bool old_value = op.opr == OPR_POSTINC || op.opr == OPR_POSTDEC;
            if( const auto bits = bit_field_at( t->left ) ) return( field_changed( *bits, op, binary, a, b, old_value ) );
            if( is_huge( op.u2.result_type ) ) {
                b = cast( b, Type::I32 );
                if( binary == Op::Sub ) b = b->op == Op::Constant ? f_.constant( Type::I32, -b->value ) : make( Op::Negate, Type::I32, b );
                const auto step = trees_.small_step( *b );
                if( step && !( op.flags & OPFLAG_VOLATILE ) ) return( trees_.step_huge_at( a, type_of( op.u2.result_type ), *step, library_routine( "_AHINCR" ), old_value ) );
                return( changed( op, a, old_value, [&]( Node* now ) { return( moved_huge( now, b ) ); } ) );
            }
            if( a->op == Op::Comma ) {
                Node* first = nullptr;
                a = trees_.without_comma( a, first );
                return( trees_.after( first, update( op, binary, a, b, old_value ) ) );
            }
            return( update( op, binary, a, b, old_value ) );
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
            bool whole = false;
            Node* a = is_made_record( t->left ) ? record_address( t->left, whole ) : expr( t->left );
            return( lvalue( op, member_address( t, a ) ) );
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
            if( t->right == NULL && t->left != NULL && t->left->op.opr == OPR_DUPE ) {      // (a near pointer that is based on the segment it is in itself)
                Node* first = nullptr;
                Node* at = trees_.steady( trees_.without_comma( cast( expr( only( t->left ) ), Type::Far ), first ), first );
                return( trees_.after( first, make( Op::MakeFar, Type::Far, trees_.segment_of( trees_.clone( at ) ), trees_.load( at, Type::U16 ) ) ) );
            }
            Node* segment = expr( t->left );
            segment = segment->type == Type::Far ? trees_.segment_of( segment ) : cast( segment, Type::U16 );      // (a pointer: the segment it leads to)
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
    // The type of a function that may be one of the library's, or a null pointer.
    TYPEPTR maybe_library( SYM_HANDLE called )
    {
        SYM_ENTRY sym;
        SymGet( front_, &sym, called );
        const TYPEPTR function = function_type( called );
        return( sym.attribs.stg_class == SC_STATIC || function == NULL || function->u.fn.parms == NULL || takes_more( function ) ? NULL : function );
    }
    // Those that are an operator: abs, labs and the rotations. A null pointer: it is another, or declared in another way.
    Node* operator_in_place( SYM_HANDLE called, const std::vector<Node*>& arguments, Type result )
    {
        struct Operator { Op op; Type type; bool has_count; const char *near_routine, *far_routine; };      // (the routine that rotates 4 bytes)
        static const std::map<std::string_view, Operator> kOperators{
            { "abs", { Op::Absolute, Type::I16, false, nullptr, nullptr } }, { "labs", { Op::Absolute, Type::I32, false, nullptr, nullptr } },
            { "_rotl", { Op::RotateLeft, Type::U16, true, nullptr, nullptr } }, { "_rotr", { Op::RotateRight, Type::U16, true, nullptr, nullptr } },
            { "_lrotl", { Op::RotateLeft, Type::U32, true, "_aNllrot", "_aFllrot" } }, { "_lrotr", { Op::RotateRight, Type::U32, true, "_aNlrrot", "_aFlrrot" } } };
        if( maybe_library( called ) == NULL ) return( nullptr );
        SYM_ENTRY sym;
        SymGet( front_, &sym, called );
        const auto it = kOperators.find( SymName( front_, &sym, called ) );
        if( it == kOperators.end() ) return( nullptr );
        const Operator& o = it->second;
        const auto fits = []( Type a, Type b ) { return( own::size_of( a ) == own::size_of( b ) && !own::is_float( a ) && a != Type::Far ); };
        if( arguments.size() != ( o.has_count ? 2 : 1 ) || !fits( result, o.type ) || !fits( arguments[0]->type, o.type ) || ( o.has_count && !fits( arguments[1]->type, Type::I16 ) ) ) return( nullptr );
        Node* n = make( o.op, o.type, cast( arguments[0], o.type ), o.has_count ? cast( arguments[1], Type::U16 ) : nullptr );
        if( o.near_routine != nullptr ) n->symbol = library_routine( big_code() ? o.far_routine : o.near_routine );
        return( cast( n, result ) );
    }
    // Which function of the library is called, where it may be done in place (OPFLAG_IN_PLACE): not one that is declared in another way than the
    // library's.
    std::optional<InPlace> library_function( SYM_HANDLE called, const std::vector<Node*>& arguments, Type result )
    {
        using own::Library;
        static const std::map<std::string_view, InPlace> kFunctions{
            { "strcpy", { Library::Strcpy, 2, 2, 0 } }, { "strcat", { Library::Strcat, 2, 2, 0 } }, { "strlen", { Library::Strlen, 1, 1, 2 } },
            { "strcmp", { Library::Strcmp, 2, 2, 2 } }, { "memcpy", { Library::Memcpy, 2, 3, 0 } }, { "memset", { Library::Memset, 1, 3, 0 } },
            { "memcmp", { Library::Memcmp, 2, 3, 2 } } };
        const TYPEPTR function = maybe_library( called );
        if( function == NULL ) return( std::nullopt );
        SYM_ENTRY sym;
        SymGet( front_, &sym, called );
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

    // `record`: the bytes of the record it gives back; `how` that is done, and the `place` for it.
    Node* call( TREEPTR t, bool result_is_used = true, int record = 0, RecordResult* how = nullptr, Node** place = nullptr )
    {
        const TYPEPTR gives = t->op.u2.result_type;     // (NULL: of statements in assembly language)
        if( how == nullptr && gives != NULL && is_record( gives ) ) return( record_of_call( t ) );
        Type type = record != 0 ? Type::U16 : gives == NULL ? Type::Void : type_of( gives );
        Node* n = f_.make( Op::Call, type );
        Node* const before = std::exchange( before_call_, nullptr );
        Node* made = call_made( t, n, type, result_is_used, record, how, place );
        made = trees_.after( before_call_, made );
        before_call_ = before;
        return( made );
    }
    Node* call_made( TREEPTR t, Node* n, Type& type, bool result_is_used, int record, RecordResult* how, Node** place )
    {
        std::vector<bool> pointers, records_given;
        bool records = false;
        for( TREEPTR parm = t->right; parm != NULL; parm = parm->left ) {      // from the first argument to the last
            if( parm->op.opr != OPR_PARM ) throw NotTaken( "a call of another form" );
            if( is_record( parm->op.u2.result_type ) ) n->arguments.push_back( record_argument( parm ) );
            else n->arguments.push_back( cast( expr( parm->right ), type_of( parm->op.u2.result_type ) ) );
            pointers.push_back( is_pointer( parm->op.u2.result_type ) );
            records_given.push_back( is_record( parm->op.u2.result_type ) );
            records = records || records_given.back();
        }
        const TREEPTR chain = t->left;
        if( chain == NULL ) throw NotTaken( "a call of another form" );
        if( chain->op.opr == OPR_FUNCNAME && n->arguments.empty() )
            if( Node* const segment = segment_given( chain->op.u2.sym_handle ) ) return( cast( segment, type ) );
        const bool far = far_, loads_ds = loads_ds_, windows = windows_;
        const SYM_HANDLE called = chain->op.u2.sym_handle;
        if( chain->op.opr == OPR_FUNCNAME && ( chain->op.flags & OPFLAG_IN_PLACE ) && !records && record == 0 && ( !f_.quick || front_.cvars.CompFlags.inline_functions ) ) {
            // (without optimization only /Oi asks for them)
            Node* made = operator_in_place( called, n->arguments, type );
            if( made == nullptr )
                if( const auto in_place = library_function( called, n->arguments, type ) ) made = call_in_place( *in_place, n->arguments, type, result_is_used );
            if( made != nullptr && f_.quick ) throw NotTaken( "a function of the library in place without optimization" );
            if( made != nullptr ) return( made );
        }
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
            Registers registers( convention );
            for( std::size_t i = 0; i < n->arguments.size(); ++i )
                // (a _fastcall function finds every record on the stack, one of a byte or a word too, which is a number here)
                n->registers.push_back( n->arguments[i]->op == Op::Record || ( convention.fastcall && records_given[i] ) ? static_cast<std::int8_t>( -1 ) : registers.take( n->arguments[i]->type, pointers[i] ) );
            if( registers.others() || convention.code != nullptr ) put_in_registers( *n, convention.registers, pointers );
        }
        n->loses = static_cast<std::uint16_t>( convention.loses );
        n->pushes_flags = convention.interrupt;
        const bool in_upper_half = convention.gives.upper_half;
        if( !convention.gives.words.empty() ) n->gives_low = static_cast<std::int8_t>( convention.gives.words[0] );
        if( convention.gives.words.size() > 1 ) n->gives_high = static_cast<std::int8_t>( convention.gives.words[1] );
        if( in_upper_half ) n->type = Type::U16;
        if( record != 0 ) {
            *how = how_given_back( record, convention );
            type = *how == RecordResult::Registers ? type_of_size( record ) : *how == RecordResult::Place || big_data() ? Type::Far : Type::U16;
            n->type = type;
            if( *how == RecordResult::Place ) {     // (pushed last)
                *place = trees_.record_variable( record );
                const auto at = convention.first_to_last ? n->arguments.end() : n->arguments.begin();
                if( convention.in_registers() ) n->registers.insert( convention.first_to_last ? n->registers.end() : n->registers.begin(), -1 );
                n->arguments.insert( at, *place );
            }
        }
        const Type float_type = own::is_float( type ) ? type : Type::Void;
        Node* float_place = nullptr;
        if( float_type != Type::Void ) {
            const RecordResult given = how_float_given_back( type, convention );
            if( given != RecordResult::Registers ) n->type = given == RecordResult::Place || big_data() ? Type::Far : Type::U16;
            if( given == RecordResult::Place ) {
                float_place = trees_.variable( type );
                n->arguments.insert( convention.first_to_last ? n->arguments.end() : n->arguments.begin(), float_place );
            }
        }
        if( chain->op.opr == OPR_FUNCNAME ) {
            Node* target = f_.make( Op::CodeAddress, far_call && convention.code == nullptr ? Type::Far : Type::U16 );
            n->a = target;
            if( convention.code != nullptr ) {
                n->code = inline_code( *convention.code );
                return( in_upper_half ? cast( make( Op::Shr, Type::U16, n, f_.constant( Type::U16, 8 ) ), type ) : n );
            }
            target->symbol = symbol( called );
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
        if( in_upper_half ) return( cast( make( Op::Shr, Type::U16, n, f_.constant( Type::U16, 8 ) ), type ) );
        if( !result_is_used || float_type == Type::Void || n->type == float_type ) return( n );
        return( float_place != nullptr ? trees_.after( n, trees_.load( trees_.clone( float_place ), float_type ) ) : trees_.load( n, float_type ) );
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

    // A switch on 4 bytes: a comparison for each case, in halves while there are many.
    void long_switch( Node* value, const SWITCHDEFN& info )
    {
        Node* first = nullptr;
        value = trees_.steady( value, first );
        if( first != nullptr ) value_step( own::Step::Kind::Evaluate, first );
        const Type type = own::is_signed( value->type ) ? Type::I32 : Type::U32;
        std::vector<own::Case> cases;
        for( CASEPTR c = info.case_list; c != NULL; c = c->next_case ) {
            unsigned_64 v = c->value;
            cases.push_back( { static_cast<std::uint32_t>( U64Low( v ) ), c->label } );
        }
        const auto less = [&]( const own::Case& a, const own::Case& b ) {
            return( type == Type::I32 ? static_cast<std::int32_t>( a.value ) < static_cast<std::int32_t>( b.value ) : a.value < b.value );
        };
        std::ranges::sort( cases, less );
        const auto ask = [&]( own::Relation relation, std::uint32_t number, int label ) {
            Node* n = make( Op::Compare, Type::I16, cast( trees_.clone( value ), type ), f_.constant( type, static_cast<std::int32_t>( number ) ) );
            n->relation = relation;
            value_step( own::Step::Kind::Branch, n, label );
        };
        const auto search = [&]( const auto& self, std::size_t from, std::size_t to ) -> void {
            constexpr std::size_t kInARow = 4;
            if( to - from <= kInARow ) {
                for( ; from < to; ++from ) ask( own::Relation::Equal, cases[from].value, cases[from].label );
                step( own::Step::Kind::Jump ).label = info.default_label;
                return;
            }
            const std::size_t half = from + ( to - from ) / 2;
            const int upper = f_.labels++;
            ask( own::Relation::GreaterEqual, cases[half].value, upper );
            self( self, from, half );
            step( own::Step::Kind::Label ).label = upper;
            self( self, half, to );
        };
        search( search, 0, cases.size() );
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
        case OPR_JUMPTRUE: value_step( own::Step::Kind::Branch, test( expr( only( t ) ) ), op.u2.label_index, true ); break;
        case OPR_JUMPFALSE: value_step( own::Step::Kind::Branch, test( expr( only( t ) ) ), op.u2.label_index, false ); break;
        case OPR_RETURN: {
            const TREEPTR next = tree->left;
            if( next == NULL || next->right == NULL ) throw NotTaken( "a return of another form" );
            if( float_result_ != Type::Void ) {
                give_back_float( expr( only( t ) ) );
                break;
            }
            if( how_ != RecordResult::None ) {
                give_back_record( only( t ) );
                break;
            }
            {
                Node* value = cast( expr( only( t ) ), result_ );
                if( gives_.upper_half ) value = make( Op::Shl, Type::U16, cast( value, Type::U16 ), f_.constant( Type::U16, 8 ) );
                value_step( own::Step::Kind::Return, value );
            }
            break;
        }
        case OPR_SWITCH: {
            Node* value = expr( only( t ) );
            if( own::size_of( value->type ) == 1 ) value = cast( value, Type::I16 );
            const SWITCHPTR info = op.u2.switch_info;
            if( own::size_of( value->type ) == 4 && !f_.quick ) {
                long_switch( value, *info );
                break;
            }
            value_step( own::Step::Kind::Switch, value );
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
    const bool may_be_quick_;
    own::Function f_;
    own::TreeBuilder trees_{ f_ };
    Type result_ = Type::Void;
    RecordResult how_ = RecordResult::None;     // the record the function gives back ...
    Type float_result_ = Type::Void;            // ... or the floating value
    std::map<std::pair<Type, std::string>, BACK_HANDLE> float_labels_;
    RegisterPlaces gives_;                      // where the result is when that is a place of the function's own
    std::map<int, int> arriving_;               // the locals, counted from 1, that have what the registers held when it began
    int result_size_ = 0;
    int result_place_ = -1;                     // ... the parameter that says where to
    BACK_HANDLE storage_ = NULL;                // (storage)
    Node* before_call_ = nullptr;               // what a call's arguments in registers of their own need done before it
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

bool own_code_flag( FrontRun& front, const char* name )
{
    const char* const value = FEGetEnv( front, name );
    return( value != NULL && *value != '\0' && std::strcmp( value, "0" ) != 0 );
}

bool own_code_gives_records( FrontRun& front )
{
    for( auto h = static_cast<pointer_uint>( front.csym.NextSymHandle ); h > 0; --h ) {
        const SYMPTR sym = SymGetPtr( front, reinterpret_cast<SYM_HANDLE>( h ) );
        if( sym->level != 0 || ( sym->flags & SYM_FUNCTION ) == 0 || ( sym->flags & SYM_DEFINED ) == 0 ) continue;
        TYPEPTR typ = sym->sym_type;
        SkipTypedefs( typ );
        if( typ->decl_type != TYP_FUNCTION ) continue;
        typ = typ->object;
        SkipTypedefs( typ );
        if( typ->decl_type == TYP_STRUCT || typ->decl_type == TYP_UNION ) return( true );
    }
    return( false );
}

TREEPTR generate_own_code( FrontRun& front, TREEPTR function )
{
    const bool tells = own_code_flag( front, "CB_OWN_CODE_WHY" );     // each function not taken, and why
    const bool off = own_code_flag( front, "CB_OWN_CODE_OFF" );
    const bool alone = own_code_flag( front, "CB_OWN_CODE_ALONE" );       // (a function that is not taken is an error)
    if( off || ( front.cvars.TargetSwitches & CGSW_X86_MSC8 ) == 0 ) return( NULL );
    const OPNODE& node = function->right->op;
    if( node.u2.func.flags & FUNC_USES_SEH ) return( NULL );
    try {
        if( front.cvars.GenSwitches & CGSW_GEN_NO_OPTIMIZATION ) {
            try {
                return( Adapter( front, node.u2.func.sym_handle, true ).run( function ) );
            } catch( const std::exception& e ) {
                if( tells ) std::fprintf( stderr, "%s: made as with optimization: %s\n", SymGetPtr( front, node.u2.func.sym_handle )->name, e.what() );
            }
        }
        return( Adapter( front, node.u2.func.sym_handle, false ).run( function ) );
    } catch( const std::exception& e ) {
        if( tells ) std::fprintf( stderr, "%s: %s\n", SymGetPtr( front, node.u2.func.sym_handle )->name, e.what() );
        if( alone ) {
            const std::string said = std::string( SymGetPtr( front, node.u2.func.sym_handle )->name ) + " is not taken: " + e.what();
            CErr2p( front, ERR_USER_ERROR_MSG, said.c_str() );
        } else refuse( front, function, e.what() );
        return( NULL );
    }
}
