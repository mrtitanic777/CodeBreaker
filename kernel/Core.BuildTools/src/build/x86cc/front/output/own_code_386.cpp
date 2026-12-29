// The syntax tree of a function given to CodeBreaker's own 32-bit code generator (build/codegen32).
#include "cvars.h"
#include "cg.h"
#include "cgdefs.h"
#include "cgswitch.h"
#include "cgprotos.h"
#include "feprotos.h"
#include "cgen.h"
#include "cfeinfo.h"
#include "frontrun.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "own_code.h"
#include "own_debug_386.h"
#include "build/codegen32/codegen32.hpp"
#include "build/codegen32/names.hpp"

namespace own = cb::build::codegen16;     // (the tree is the 16-bit generator's)
using cb::build::codegen32::ObjectName;
using own::Node;
using own::Op;
using own::Type;

namespace {

// Thrown for what the tree has and the generator is not told of: the function goes to the other one.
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
        for( tree = tree->left; tree != NULL; tree = tree->left ) {
            if( statement( tree ) ) {
                break;
            }
        }
        if( tree == NULL ) throw NotTaken( "no end" );
        const bool shows = own_code_flag( front_, "CB_OWN_CODE_SHOW" );    // the instructions after each step
        std::string steps;
        own::Result made = cb::build::codegen32::generate( f_, shows ? &steps : nullptr );
        if( shows ) std::fprintf( stderr, "== %s\n%s", SymGetPtr( front_, function_ )->name, steps.c_str() );
        if( !made.made ) throw NotTaken( made.why );
        const unsigned start = write_own_code( *front_.back, function_, made.code, names_ );
        if( front_.cvars.CompFlags.own_debug_lines ) {      // (its lines and the places of its variables are not told yet)
            own_debug_function d;
            d.symbol = function_;
            d.start = start;
            d.size = d.end = made.code.bytes.size();
            add_own_debug( front_, d );
        }
        return( tree );
    }

private:
    static constexpr std::int8_t kECX = 1, kEDX = 2;    // (codegen32/machine.hpp)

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
            if( typ->u.p.decl_flags & FLAG_BASED ) throw NotTaken( "a based pointer" );
            break;
        default: break;
        }
        return( type_of_kind( CGenType( front_, typ ) ) );
    }
    static void near_only( op_flags flags )
    {
        if( Far16Pointer( flags ) || ( flags & ( OPFLAG_HUGEPTR | OPFLAG_FARPTR ) ) != 0 ) throw NotTaken( "a far pointer" );
    }
    static bool is_record( TYPEPTR typ )
    {
        SkipTypedefs( typ );
        return( typ->decl_type == TYP_STRUCT || typ->decl_type == TYP_UNION );
    }

    // --- names ---
    own::SymbolId name( const ObjectName& n )
    {
        for( std::size_t i = 0; i < names_.size(); ++i )
            if( names_[i].kind == n.kind && names_[i].symbol == n.symbol && names_[i].label == n.label ) return( static_cast<own::SymbolId>( i + 1 ) );
        names_.push_back( n );
        f_.declared.resize( names_.size() );
        return( static_cast<own::SymbolId>( names_.size() ) );
    }
    // The number Microsoft's compiler gives a name.
    int declared( SYM_HANDLE handle ) const
    {
        const int number = front_.csym.names.number_of( static_cast<unsigned>( reinterpret_cast<pointer_uint>( handle ) ) );
        const bool shows = own_code_flag( front_, "CB_OWN_CODE_NAMES" );
        if( shows ) std::fprintf( stderr, "name %s %d\n", SymGetPtr( front_, handle )->name == nullptr ? SymName( front_, SymGetPtr( front_, handle ), handle ) : SymGetPtr( front_, handle )->name, number );
        return( number );
    }
    own::SymbolId symbol( SYM_HANDLE handle )
    {
        const own::SymbolId id = name( { ObjectName::Kind::Symbol, handle, nullptr, 0 } );
        f_.declared[id - 1] = declared( handle );
        return( id );
    }

    int local( SYM_HANDLE handle, const SYM_ENTRY& sym )
    {
        const auto known = locals_.find( handle );
        if( known != locals_.end() ) return( known->second );
        own::Local l;
        l.declared = declared( handle );
        TYPEPTR typ = sym.sym_type;
        SkipTypedefs( typ );
        l.size = static_cast<int>( SizeOfArg( front_, typ ) );   // (TypeSize gives how many elements an array has)
        l.is_volatile = ( sym.mods & FLAG_VOLATILE ) != 0 || ( sym.flags & ( SYM_USED_IN_PRAGMA | SYM_TRY_VOLATILE ) ) != 0;
        l.is_record = is_record( typ ) || typ->decl_type == TYP_ARRAY || l.size > 4;
        l.type = l.is_record ? Type::Void : type_of( typ );
        f_.locals.push_back( l );
        const int n = static_cast<int>( f_.locals.size() ) - 1;
        locals_.emplace( handle, n );
        return( n );
    }

    // --- the function ---
    struct Convention {
        bool callee_pops = false;
        bool fastcall = false;      // the first two arguments of 4 bytes and less in ECX and EDX
        bool of_object = false;     // the first argument in ECX, when it is an integer: `parm [ecx] value [eax]`, as rebuilt modules have methods
        int in_registers() const { return( fastcall ? 2 : of_object ? 1 : 0 ); }
    };
    bool comes_in_eax( SYM_HANDLE handle )
    {
        const TYPEPTR typ = function_type( handle );
        if( typ == NULL ) return( false );
        const Type type = type_of( typ->object );
        return( type == Type::Void || own::size_of( type ) <= 4 );
    }
    Convention convention_of( SYM_HANDLE handle )
    {
        const auto cclass = static_cast<call_class>( reinterpret_cast<pointer_uint>( FEAuxInfo( front_, handle, FEINF_CALL_CLASS ) ) );
        const auto target = static_cast<call_class_target>( reinterpret_cast<pointer_uint>( FEAuxInfo( front_, handle, FEINF_CALL_CLASS_TARGET ) ) );
        if( target & ( FECALL_X86_INTERRUPT | FECALL_X86_GROW_STACK | FECALL_X86_TOUCH_STACK | FECALL_X86_PROLOG_HOOKS | FECALL_X86_EPILOG_HOOKS | FECALL_X86_THUNK_PROLOG
          | FECALL_X86_EMIT_FUNCTION_NAME | FECALL_X86_FAR_CALL | FECALL_X86_LOAD_DS_ON_ENTRY | FECALL_X86_FAR16_CALL ) ) throw NotTaken( "a convention of its own" );
        if( cclass & ( FECALL_GEN_MAKE_CALL_INLINE | FECALL_GEN_PARMS_BY_ADDRESS | FECALL_GEN_SETJMP_KLUGE | FECALL_GEN_REVERSE_PARMS ) ) throw NotTaken( "a call of another kind" );
        SYM_ENTRY sym;
        const aux_info* inf = FindInfo( front_, &sym, handle );
        if( inf->code != NULL ) throw NotTaken( "a call made in place" );
        const bool caller_pops = ( cclass & FECALL_GEN_CALLER_POPS ) != 0;
        const bool of_fastcall = inf == &FastcallInfo( front_ ) || ( inf == &DefaultInfo( front_ ) && front_.callinfo.DftCallConv == &FastcallInfo( front_ ) );
        const bool fastcall = of_fastcall && !VarFunc( front_, &sym );
        const bool of_object = !of_fastcall && inf->parms != NULL && HW_CEqual( inf->parms[0], HW_ECX ) && HW_CEqual( inf->parms[1], HW_EMPTY ) && !VarFunc( front_, &sym );
        if( !of_fastcall && !of_object && inf->parms != CdeclInfo( front_ ).parms ) throw NotTaken( "arguments in registers" );
        if( ( target & FECALL_X86_SPECIAL_RETURN ) && ( !HW_CEqual( inf->returns, HW_EAX ) || !comes_in_eax( handle ) ) ) throw NotTaken( "a result of its own" );
        if( !HW_CSubset( inf->save, HW_EBX ) || !HW_CSubset( inf->save, HW_ESI ) || !HW_CSubset( inf->save, HW_EDI ) || !HW_CSubset( inf->save, HW_EBP ) )
            throw NotTaken( "a function that keeps fewer registers" );
        if( !HW_CSubset( inf->save, HW_ESP ) ) throw NotTaken( "a function that leaves ESP elsewhere" );
        if( handle == function_ && ( HW_COvlap( inf->save, HW_EAX ) || HW_COvlap( inf->save, HW_ECX ) || HW_COvlap( inf->save, HW_EDX ) ) ) throw NotTaken( "a function that keeps more registers" );
        if( HW_CSubset( inf->save, HW_SS ) && ( !HW_CSubset( inf->save, HW_DS ) || !HW_CSubset( inf->save, HW_ES ) ) ) throw NotTaken( "a function that leaves another segment" );
        if( target & ( FECALL_X86_NO_8087_RETURNS | FECALL_X86_NO_FLOAT_REG_RETURNS ) ) throw NotTaken( "a float in registers of its own" );
        return( Convention{ !caller_pops, fastcall, of_object } );
    }

    void about_the_function()
    {
        SYM_ENTRY sym;
        SymGet( front_, &sym, function_ );
        if( FEAttr( front_, static_cast<cg_sym_handle>( function_ ) ) & ( FE_COMMON | FE_NAKED | FE_THREAD_DATA ) ) throw NotTaken( "a function of its own kind" );
        TYPEPTR typ = sym.sym_type;
        SkipTypedefs( typ );
        result_ = type_of( typ->object );
        f_.result = result_;
        const Convention convention = convention_of( function_ );
        f_.processor = 4;
        f_.favour_size = ( front_.cvars.TargetSwitches & CGSW_X86_MSVC_SIZE ) != 0;
        f_.shortest = f_.favour_size && ( front_.cvars.GenSwitches & CGSW_GEN_SUPER_OPTIMAL ) != 0;      // (-oh)
        int at = 0, in_registers = 0;
        for( SYM_HANDLE h = sym.u.func.parms; h != SYM_NULL; ) {
            SYM_ENTRY p;
            SymGet( front_, &p, h );
            if( p.sym_type->decl_type == TYP_DOT_DOT_DOT ) break;
            own::Local& l = f_.locals[static_cast<std::size_t>( local( h, p ) )];
            l.parameter = true;
            const bool is_first = at == 0;      // (of a method the first parameter, or none)
            if( !l.is_record && in_registers < convention.in_registers() && ( convention.fastcall || ( is_first && l.size <= 4 ) ) ) l.passed = in_registers++ == 0 ? kECX : kEDX;
            else {
                l.offset = at;
                at += ( l.size + 3 ) & ~3;
            }
            h = p.handle;
        }
        if( convention.callee_pops ) f_.pops = at;
    }

    // --- expressions ---
    Node* make( Op op, Type type, Node* a = nullptr, Node* b = nullptr )
    {
        Node* n = f_.make( op, type );
        n->a = a;
        n->b = b;
        return( n );
    }
    Node* cast( Node* n, Type type )
    {
        if( type == Type::Void || n->type == type ) return( n );
        if( n->type == Type::Void ) throw NotTaken( "the value of nothing" );
        return( make( Op::Cast, type, n ) );
    }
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
        near_only( op.flags );
        if( ( op.flags & OPFLAG_RVALUE ) == 0 ) return( address );
        return( load( address, type_of( op.u2.result_type ), ( op.flags & OPFLAG_VOLATILE ) != 0 ) );
    }
    Node* add_to_address( Node* address, Node* by )
    {
        if( own::size_of( address->type ) != 4 ) throw NotTaken( "an address of another kind" );
        return( make( Op::Add, address->type, address, cast( by, Type::U32 ) ) );
    }
    // The address of an element of an array.
    Node* element_address( TREEPTR t )
    {
        Node* a = expr( t->left );
        Node* by = cast( expr( t->right ), Type::I32 );
        const int size = static_cast<int>( SizeOfArg( front_, t->op.u2.result_type ) );
        if( size != 1 ) by = make( Op::Mul, Type::I32, by, f_.constant( Type::I32, size ) );
        return( add_to_address( a, by ) );
    }
    Node* symbol_address( SYM_HANDLE handle, bool& is_volatile )
    {
        SYM_ENTRY sym;
        SymGet( front_, &sym, handle );
        is_volatile = ( sym.mods & FLAG_VOLATILE ) != 0;
        if( sym.flags & SYM_FUNC_RETURN_VAR ) throw NotTaken( "the function's result" );
        if( sym.mods & ( FLAG_FAR | FLAG_HUGE | FLAG_BASED ) ) throw NotTaken( "a far variable" );
        if( sym.flags & SYM_FUNCTION ) {
            const aux_info* inf = FindInfo( front_, &sym, handle );
            if( inf->code != NULL ) throw NotTaken( "a function made in place" );
            Node* n = f_.make( Op::CodeAddress, Type::U32 );
            n->symbol = symbol( handle );
            return( n );
        }
        if( sym.attribs.stg_class == SC_AUTO || sym.attribs.stg_class == SC_REGISTER || locals_.count( handle ) != 0 ) {
            Node* n = f_.make( Op::LocalAddress, Type::U32 );
            n->local = local( handle, sym );
            return( n );
        }
        if( ( sym.flags & SYM_BASED_STACK_VARS ) || ( FEAttr( front_, static_cast<cg_sym_handle>( handle ) ) & FE_THREAD_DATA ) ) throw NotTaken( "a variable of its own kind" );
        Node* n = f_.make( Op::GlobalAddress, Type::U32 );
        n->symbol = symbol( handle );
        return( n );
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
    static bool works_on_low_bits( Op op ) { return( op == Op::Add || op == Op::Sub || op == Op::And || op == Op::Or || op == Op::Xor || op == Op::Shl ); }
    static bool changes( const Node* n )
    {
        if( n->op == Op::Assign || n->op == Op::Update || n->op == Op::Call ) return( true );
        for( const Node* k : { n->a, n->b, n->c } )
            if( k != nullptr && changes( k ) ) return( true );
        return( false );
    }
    Node* update( const OPNODE& op, Op binary, Node* address, Node* by, bool old_value )
    {
        const Type type = type_of( op.u2.result_type );
        const bool shifts = binary == Op::Shl || binary == Op::Shr;
        // (what it is worked out as: the wider type of the two, unsigned when either is)
        const auto grown = []( Type a ) { return( own::size_of( a ) < 4 ? Type::I32 : a ); };
        const Type left = grown( type ), right = grown( by->type );
        const Type wide = shifts || !own::is_signed( left ) ? left : right;
        if( works_on_low_bits( binary ) || binary == Op::Shr || type == wide ) {
            Node* n = make( Op::Update, type, address, cast( by, shifts ? Type::U32 : type ) );
            n->binary = binary;
            n->old_value = old_value;
            n->is_volatile = ( op.flags & OPFLAG_VOLATILE ) != 0;
            return( n );
        }
        if( old_value || changes( address ) || ( op.flags & OPFLAG_VOLATILE ) ) throw NotTaken( "a change in place" );
        Node* value = make( binary, wide, cast( load( address, type, false ), wide ), cast( by, wide ) );
        value->in_place = true;
        return( make( Op::Assign, type, address, cast( value, type ) ) );
    }

    Node* number( const OPNODE& op )
    {
        const auto v = static_cast<std::int32_t>( op.u2.ulong_value );
        switch( op.u1.const_type ) {
        case TYP_BOOL: case TYP_UCHAR: return( f_.constant( Type::U8, static_cast<std::uint8_t>( v ) ) );
        case TYP_CHAR: return( f_.constant( Type::I8, static_cast<std::int8_t>( v ) ) );
        case TYP_SHORT: return( f_.constant( Type::I16, static_cast<std::int16_t>( v ) ) );
        case TYP_USHORT: return( f_.constant( Type::U16, static_cast<std::uint16_t>( v ) ) );
        case TYP_INT: case TYP_LONG: return( f_.constant( Type::I32, v ) );
        case TYP_UINT: case TYP_ULONG: return( f_.constant( Type::U32, v ) );
        case TYP_POINTER: near_only( op.flags ); return( f_.constant( Type::U32, v ) );
        default: throw NotTaken( "a number of another kind" );
        }
    }

    Node* expr( TREEPTR t )
    {
        const OPNODE& op = t->op;
        switch( op.opr ) {
        case OPR_PUSHINT: return( number( op ) );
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
            if( text->flags & ( STRLIT_CONST | STRLIT_FAR ) ) throw NotTaken( "a string of another kind" );
            Emit1String( front_, text );
            Node* n = f_.make( Op::GlobalAddress, Type::U32 );
            n->symbol = name( { ObjectName::Kind::Text, nullptr, text->back_handle, static_cast<int>( StringSegment( front_, text ) ) } );
            return( n );
        }
        case OPR_NEG: { const Type type = type_of( op.u2.result_type ); return( make( Op::Negate, type, cast( expr( only( t ) ), type ) ) ); }
        case OPR_COM: { const Type type = type_of( op.u2.result_type ); return( make( Op::Complement, type, cast( expr( only( t ) ), type ) ) ); }
        case OPR_NOT: return( make( Op::Not, Type::I32, expr( only( t ) ) ) );
        case OPR_ADDROF: case OPR_NOP: return( expr( only( t ) ) );
        case OPR_ADD: case OPR_SUB: case OPR_MUL: case OPR_DIV: case OPR_MOD: case OPR_OR: case OPR_AND: case OPR_XOR: case OPR_RSHIFT: case OPR_LSHIFT: {
            const Type type = type_of( op.u2.result_type );
            const Op binary = *binary_of( op.opr );
            const bool shifts = binary == Op::Shl || binary == Op::Shr;
            Node* a = expr( t->left );
            Node* b = expr( t->right );
            return( make( binary, type, cast( a, type ), cast( b, shifts ? Type::U32 : type ) ) );
        }
        case OPR_CMP: {
            const Type type = type_of( op.u2.compare_type );
            Node* a = cast( expr( t->left ), type );
            Node* n = make( Op::Compare, Type::I32, a, cast( expr( t->right ), type ) );
            switch( op.u1.cc ) {
            case CC_EQ: n->relation = own::Relation::Equal; break;
            case CC_NE: n->relation = own::Relation::NotEqual; break;
            case CC_LT: n->relation = own::Relation::Less; break;
            case CC_LE: n->relation = own::Relation::LessEqual; break;
            case CC_GT: n->relation = own::Relation::Greater; break;
            case CC_GE: n->relation = own::Relation::GreaterEqual; break;
            default: throw NotTaken( "a comparison of another kind" );
            }
            return( n );
        }
        case OPR_OR_OR: case OPR_AND_AND: {
            Node* a = expr( t->left );
            return( make( op.opr == OPR_OR_OR ? Op::OrOr : Op::AndAnd, Type::I32, a, expr( t->right ) ) );
        }
        case OPR_QUESTION: {
            const Type type = type_of( op.u2.result_type );
            if( t->right == NULL || t->right->op.opr != OPR_COLON ) throw NotTaken( "a choice of another form" );
            Node* n = make( Op::Choose, type, expr( t->left ) );
            n->b = cast( expr( t->right->left ), type );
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
            const Type type = type_of( op.u2.result_type );
            Node* a = expr( t->left );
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
            near_only( op.flags );
            Node* a = expr( only( t ) );
            TYPEPTR typ = op.u2.result_type;
            SkipTypedefs( typ );
            if( typ->object == NULL ) throw NotTaken( "what a pointer of no kind leads to" );
            if( ( op.flags & OPFLAG_RVALUE ) == 0 ) return( a );
            return( load( a, type_of( typ->object ), ( op.flags & OPFLAG_VOLATILE ) != 0 ) );
        }
        case OPR_DOT: case OPR_ARROW: {
            Node* a = expr( t->left );
            return( lvalue( op, add_to_address( a, expr( t->right ) ) ) );
        }
        case OPR_INDEX: return( lvalue( op, element_address( t ) ) );
        case OPR_CONVERT: {
            TYPEPTR typ = op.u2.result_type;
            SkipTypedefs( typ );
            Node* a = expr( only( t ) );
            return( typ->decl_type == TYP_VOID ? a : cast( a, type_of( typ ) ) );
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

    // What is narrower than an int is an int where no parameter as narrow is declared for it: without a prototype and after `...` (C's
    // promotion, which the front end leaves to the code generator), and for an enum, which is an int to Microsoft C.
    void widen( std::vector<Node*>& arguments, TYPEPTR function, bool old_style )
    {
        const TYPEPTR* parm = function != NULL ? function->u.fn.parms : NULL;
        for( Node*& a : arguments ) {
            TYPEPTR to = NULL;
            if( parm != NULL && *parm != NULL && ( *parm )->decl_type != TYP_DOT_DOT_DOT ) {
                to = *parm++;
                SkipTypedefs( to );
            }
            if( own::size_of( a->type ) == 4 ) continue;
            if( to == NULL || to->decl_type == TYP_ENUM ) a = cast( a, Type::I32 );
            else if( to->decl_type != TYP_VOID && own::size_of( type_of( to ) ) > own::size_of( a->type ) ) a = cast( a, old_style ? Type::I32 : type_of( to ) );
        }
    }
    static bool takes_more( TYPEPTR function )
    {
        if( function == NULL || function->u.fn.parms == NULL ) return( false );
        for( const TYPEPTR* parm = function->u.fn.parms; *parm != NULL; ++parm )
            if( ( *parm )->decl_type == TYP_DOT_DOT_DOT ) return( true );
        return( false );
    }

    Node* call( TREEPTR t )
    {
        if( t->op.u2.result_type == NULL ) throw NotTaken( "a call made in place" );      // (__asm)
        const Type type = type_of( t->op.u2.result_type );
        Node* n = f_.make( Op::Call, type );
        for( TREEPTR parm = t->right; parm != NULL; parm = parm->left ) {      // from the first argument to the last
            if( parm->op.opr != OPR_PARM ) throw NotTaken( "a call of another form" );
            if( is_record( parm->op.u2.result_type ) ) throw NotTaken( "a record as an argument" );
            n->arguments.push_back( cast( expr( parm->right ), type_of( parm->op.u2.result_type ) ) );
        }
        const TREEPTR chain = t->left;
        if( chain == NULL ) throw NotTaken( "a call of another form" );
        const SYM_HANDLE called = chain->op.u2.sym_handle;
        SYM_ENTRY callee;
        if( FindInfo( front_, &callee, called )->code != NULL ) throw NotTaken( "a call made in place" );
        const char* id = callee.name;
        if( chain->op.opr == OPR_FUNCNAME && id != NULL && ( std::strcmp( id, "_alloca" ) == 0 || std::strcmp( id, "alloca" ) == 0 ) ) throw NotTaken( "_alloca" );
        const Convention convention = convention_of( called );
        const TYPEPTR prototype = function_type( called );
        widen( n->arguments, prototype, ( callee.flags & SYM_OLD_STYLE_FUNC ) != 0 );
        n->callee_pops = convention.callee_pops;
        if( convention.callee_pops && takes_more( prototype ) ) throw NotTaken( "a call with as many arguments as are given" );
        if( convention.in_registers() != 0 )
            for( int i = 0; i < static_cast<int>( n->arguments.size() ); ++i ) n->registers.push_back( i >= convention.in_registers() ? -1 : i == 0 ? kECX : kEDX );
        if( chain->op.opr == OPR_FUNCNAME ) {
            if( IsInLineFunc( front_, called ) ) throw NotTaken( "a call made in place" );
            n->a = f_.make( Op::CodeAddress, Type::U32 );
            n->a->symbol = symbol( called );
        } else if( chain->op.opr == OPR_CALL_INDIRECT ) {
            n->a = cast( expr( only( chain ) ), Type::U32 );
        } else throw NotTaken( "a call of another form" );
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
        case OPR_NEWBLOCK: case OPR_ENDBLOCK: case OPR_NOP: break;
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
            if( value->type != Type::U32 ) value = cast( value, Type::I32 );
            value_step( own::Step::Kind::Switch, value );
            const SWITCHPTR info = op.u2.switch_info;
            f_.body.back().label = info->default_label;
            for( CASEPTR c = info->case_list; c != NULL; c = c->next_case ) {
                unsigned_64 v = c->value;
                f_.body.back().cases.push_back( { static_cast<std::uint32_t>( U64Low( v ) ), c->label } );
            }
            break;
        }
        case OPR_FUNCEND: step( own::Step::Kind::Return ); return( true );
        case OPR_STMT: case OPR_FUNCTION: case OPR_TRY: case OPR_EXCEPT: case OPR_FINALLY: case OPR_UNWIND: case OPR_END_FINALLY: throw NotTaken( "a statement of another kind" );
        default: value_step( own::Step::Kind::Evaluate, expr( t ) ); break;
        }
        return( false );
    }

    FrontRun& front_;
    SYM_HANDLE function_;
    own::Function f_;
    Type result_ = Type::Void;
    std::map<SYM_HANDLE, int> locals_;
    std::vector<ObjectName> names_;
};

}  // namespace

bool own_code_flag( FrontRun& front, const char* name )
{
    const char* const value = FEGetEnv( front, name );
    return( value != NULL && *value != '\0' && std::strcmp( value, "0" ) != 0 );
}

TREEPTR generate_own_code( FrontRun& front, TREEPTR function )
{
    const bool tells = own_code_flag( front, "CB_OWN_CODE_WHY" );     // each function not taken, and why
    const bool off = own_code_flag( front, "CB_OWN_CODE_OFF" );
    const bool whole = own_code_flag( front, "CB_OWN_CODE_WHOLE" );   // every function by the generator that takes them all
    if( off || ( front.cvars.TargetSwitches & CGSW_X86_MSVC ) == 0 ) return( NULL );
    const OPNODE& node = function->right->op;
    const SYM_HANDLE self = node.u2.func.sym_handle;
    const auto tell = [&]( const char* by, const std::exception& e ) {
        if( tells ) std::fprintf( stderr, "%s: %s%s\n", SymGetPtr( front, self )->name, by, e.what() );
    };
    if( !whole && ( front.cvars.GenSwitches & CGSW_GEN_NO_OPTIMIZATION ) == 0 && ( node.u2.func.flags & FUNC_USES_SEH ) == 0
      && ( front.cvars.TargetSwitches & CGSW_X86_NEED_STACK_FRAME ) == 0 ) {
        try {
            return( Adapter( front, self ).run( function ) );
        } catch( const std::exception& e ) {
            tell( "", e );
        }
    }
    try {
        return( generate_whole_code( front, self, function ) );
    } catch( const std::exception& e ) {
        tell( "not taken at all: ", e );
        return( NULL );
    }
}
