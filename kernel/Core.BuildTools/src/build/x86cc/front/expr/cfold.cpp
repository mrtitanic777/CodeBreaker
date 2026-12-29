/****************************************************************************
*
*                            Open Watcom Project
*
* Copyright (c) 2002-2026 The Open Watcom Contributors. All Rights Reserved.
*    Portions Copyright (c) 1983-2002 Sybase, Inc. All Rights Reserved.
*
*  ========================================================================
*
*    This file contains Original Code and/or Modifications of Original
*    Code as defined in and that are subject to the Sybase Open Watcom
*    Public License version 1.0 (the 'License'). You may not use this file
*    except in compliance with the License. BY USING THIS FILE YOU AGREE TO
*    ALL TERMS AND CONDITIONS OF THE LICENSE. A copy of the License is
*    provided with the Original Code and Modifications, and is also
*    available at www.sybase.com/developer/opensource.
*
*    The Original Code and all software distributed under the License are
*    distributed on an 'AS IS' basis, WITHOUT WARRANTY OF ANY KIND, EITHER
*    EXPRESS OR IMPLIED, AND SYBASE AND ALL CONTRIBUTORS HEREBY DISCLAIM
*    ALL SUCH WARRANTIES, INCLUDING WITHOUT LIMITATION, ANY WARRANTIES OF
*    MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE, QUIET ENJOYMENT OR
*    NON-INFRINGEMENT. Please see the License for the specific language
*    governing rights and limitations under the License.
*
*  ========================================================================
*
* Description:  Expression tree folding (compile time math).
*
****************************************************************************/


#include "cvars.h"
#include "i64.h"

#include "clibext.h"
#include "frontrun.hpp"


#define U64_DOUBLE_CORRECTION   (2.0 * ( static_cast<double>(9223372036854775807LL) + 1.0 ))


static bool IsConstantZero( FrontRun& front, TREEPTR tree );

static uint_32 DoOp32( uint_32 left, opr_code opr, uint_32 right, bool sign )
{
    uint_32         value;

    switch( opr ) {
    case OPR_ADD:
        value = left + right;
        break;
    case OPR_SUB:
        value = left - right;
        break;
    case OPR_MUL:
        value = left * right;
        break;
    case OPR_DIV:
        if( right == 0 ) {
            value = 0;
        } else {
            if( sign ) {
                /* with 64 bits: the smallest number by -1 stops the processor with 32 */
                value = static_cast<uint_32>(static_cast<long long>(static_cast<int_32>(left)) / static_cast<int_32>(right));
            } else {
                value = left / right;
            }
        }
        break;
    case OPR_MOD:
        if( right == 0 ) {
            value = 0;
        } else {
            if( sign ) {
                value = static_cast<uint_32>(static_cast<long long>(static_cast<int_32>(left)) % static_cast<int_32>(right));
            } else {
                value = left % right;
            }
        }
        break;
    case OPR_RSHIFT:
        if( sign ) {
            value = static_cast<int_32>(left) >> static_cast<int_32>(right);
        } else {
            value = left >> right;
        }
        break;
    case OPR_LSHIFT:
        value = left << right;
        break;
    case OPR_OR:
        value = left | right;
        break;
    case OPR_OR_OR:
        value = left || right;
        break;
    case OPR_AND:
        value = left & right;
        break;
    case OPR_AND_AND:
        value = left && right;
        break;
    case OPR_XOR:
        value = left ^ right;
        break;
    case OPR_NEG:
        value = - static_cast<int_32>(right);
        break;
    case OPR_COM:
        value = ~ right;
        break;
    case OPR_NOT:
        value = ! right;
        break;
    default:
        value = 0;
    }
    return( value );
}


static uint64 DoOp64( uint64 left, opr_code opr, uint64 right, bool sign )
{
    uint64          tmp;
    uint64          value;
    int             shift;

    switch( opr ) {
    case OPR_ADD:
        U64Add( &value, &left, &right );
        break;
    case OPR_SUB:
        U64Sub( &value, &left, &right );
        break;
    case OPR_MUL:
        U64Mul( &value, &left, &right );
        break;
    case OPR_DIV:
        if( U64isZero( right ) ) {
            Set64ValZero( value );
        } else if( sign ) {
            I64Div( &left, &right, &value, &tmp );
        } else {
            U64Div( &left, &right, &value, &tmp );
        }
        break;
    case OPR_MOD:
        if( U64isZero( right ) ) {
            Set64ValZero( value );
        } else if( sign ) {
            I64Div( &left, &right, &tmp, &value );
        } else {
            U64Div( &left, &right, &tmp, &value );
        }
        break;
    case OPR_LSHIFT:
    case OPR_RSHIFT:
        shift = U64Low( right );
        if( opr == OPR_LSHIFT )
            shift = -shift;
        if( shift > 0 ) {
            if( sign ) {
                I64ShiftR( &value, &left, shift );
            } else {
                U64ShiftR( &value, &left, shift );
            }
        } else {
            shift = -shift;
            U64ShiftL( &value, &left, shift );
        }
        break;
    case OPR_OR:
        U64Or( value, left, right );
        break;
    case OPR_OR_OR:
        Set64ValU32( value, U64isntZero( right ) || U64isntZero( left ) );
        break;
    case OPR_AND:
        U64And( value, left, right );
        break;
    case OPR_AND_AND:
        Set64ValU32( value, U64isntZero( right ) && U64isntZero( left ) );
        break;
    case OPR_XOR:
        U64Xor( value, left, right );
        break;
    case OPR_NEG:
        U64Neg( &value, &right );
//        value = - right;
        break;
    case OPR_COM:
        U64Not( value, right );
        break;
    case OPR_NOT:
        Set64ValU32( value, U64isZero( right ) );
        break;
    default:
        Set64ValZero( value );
    }
    return( value );
}

static int DoSignedOp( FrontRun& front, TREEPTR op1, TREEPTR tree, TREEPTR op2 )
/*************************************************************/
{
    int_32          value;
    int_32          left;
    int_32          right;
    DATA_TYPE       const_type;

    left = 0;
    const_type = tree->u.expr_type->decl_type;
    if( op1 != NULL ) {
        left = op1->op.u2.long_value;
    }
    right = op2->op.u2.long_value;
    if( tree->op.opr == OPR_CMP ) {
        switch( tree->op.u1.cc ) {
        case CC_EQ:
            value = (left == right);
            break;
        case CC_NE:
            value = (left != right);
            break;
        case CC_GT:
            value = (left > right);
            break;
        case CC_GE:
            value = (left >= right);
            break;
        case CC_LT:
            value = (left < right);
            break;
        case CC_LE:
            value = (left <= right);
            break;
        default:
            assert( 0 );
            value = 0;
            break;
        }
        const_type = TYP_INT;
        tree->op.u2.long_value = static_cast<target_int>(value);
    } else {
        value = DoOp32( left, tree->op.opr, right, true );
        if( const_type == TYP_LONG ) {
            tree->op.u2.long_value = value;
        } else {
            tree->op.u2.long_value = static_cast<target_int>(value);
        }
    }
    tree->op.opr = OPR_PUSHINT;
    tree->op.u1.const_type = const_type;
    tree->left = NULL;
    tree->right = NULL;
    FreeExprNode( front, op1 );
    FreeExprNode( front, op2 );
    return( 1 );
}


static uint_32 UnsignedOperand( TREEPTR tree, uint_32 value )
/************************************************************
 * An operand as the operation on unsigned numbers sees it: with a 16-bit int,
 * the -16 in -16 / 1000u is 65520, though its leaf still holds 32 bits of -16.
 */
{
    DATA_TYPE       oper_type;

    if( tree->op.opr == OPR_CMP ) {
        oper_type = tree->op.u2.compare_type->decl_type;
    } else {
        oper_type = tree->u.expr_type->decl_type;
    }
    if( oper_type == TYP_UINT )
        return( static_cast<target_uint>(value) );
    return( value );
}


static int DoUnSignedOp( FrontRun& front, TREEPTR op1, TREEPTR tree, TREEPTR op2 )
/***************************************************************/
{
    uint_32         value;
    uint_32         left;
    uint_32         right;
    DATA_TYPE       const_type;

    left = 0;
    const_type = tree->u.expr_type->decl_type;
    if( op1 != NULL ) {
        left = UnsignedOperand( tree, op1->op.u2.ulong_value );
    }
    right = op2->op.u2.ulong_value;
    if( tree->op.opr != OPR_LSHIFT && tree->op.opr != OPR_RSHIFT ) {
        right = UnsignedOperand( tree, right );
    }
    if( tree->op.opr == OPR_CMP ) {
        switch( tree->op.u1.cc ) {
        case CC_EQ:
            value = (left == right);
            break;
        case CC_NE:
            value = (left != right);
            break;
        case CC_GT:
            value = (left > right);
            break;
        case CC_GE:
            value = (left >= right);
            break;
        case CC_LT:
            value = (left < right);
            break;
        case CC_LE:
            value = (left <= right);
            break;
        default:
            assert( 0 );
            value = 0;
            break;
        }
        const_type = TYP_INT;
        tree->op.u2.long_value = static_cast<target_int>(value);
    } else {
        value = DoOp32( left, tree->op.opr, right, false );
        if( const_type == TYP_ULONG || const_type == TYP_POINTER ) {
            tree->op.u2.ulong_value = value;
        } else {
            tree->op.u2.ulong_value = static_cast<target_uint>(value);
        }
    }
    tree->op.opr = OPR_PUSHINT;
    tree->op.u1.const_type = const_type;
    tree->left = NULL;
    tree->right = NULL;
    FreeExprNode( front, op1 );
    FreeExprNode( front, op2 );
    return( 1 );
}


int64 LongValue64( FrontRun& front, TREEPTR leaf )
/*******************************/
{
    int64           value;
    int_32          val32;
    FLOATVAL        *flt;
    char            *endptr;
    long_double     ld;
    bool            sign;

    switch( leaf->op.u1.const_type ) {
    case TYP_CHAR:
        sign = true;
        val32 = static_cast<signed char>(leaf->op.u2.ulong_value);
        break;
    case TYP_UCHAR:
        sign = false;
        val32 = static_cast<unsigned char>(leaf->op.u2.ulong_value);
        break;
    case TYP_SHORT:
        sign = true;
        val32 = static_cast<target_short>(leaf->op.u2.ulong_value);
        break;
    case TYP_USHORT:
        sign = false;
        val32 = static_cast<target_ushort>(leaf->op.u2.ulong_value);
        break;
    case TYP_INT:
        sign = true;
        val32 = static_cast<target_int>(leaf->op.u2.ulong_value);
        break;
    case TYP_UINT:
        sign = false;
        val32 = static_cast<target_uint>(leaf->op.u2.ulong_value);
        break;
    case TYP_LONG:
        sign = true;
        val32 = static_cast<target_long>(leaf->op.u2.ulong_value);
        break;
    case TYP_POINTER:
    case TYP_ULONG:
        sign = false;
        val32 = leaf->op.u2.ulong_value;
        break;
    case TYP_LONG64:
    case TYP_ULONG64:
        return( leaf->op.u2.ulong64_value );
        break;
    case TYP_FLOAT:
    case TYP_DOUBLE:
    case TYP_LONG_DOUBLE:
        sign = true;
        flt = leaf->op.u2.float_value;
        if( flt->len == 0 ) {
            ld = flt->ld;
        } else {
            __Strtold( flt->string, &ld, &endptr );
        }
        CMemFree( front, flt );
        value.u._64[0] = static_cast<uint_64>(static_cast<int_64>(ld.u.value));
        return( value );
    default:
        sign = false;
        val32 = 0;
        break;
    }
    if( sign ) {
        Set64ValI32( value, val32 );
    } else {
        Set64ValU32( value, val32 );
    }
    return( value );
}


static int DoUnSignedOp64( FrontRun& front, TREEPTR op1, TREEPTR tree, TREEPTR op2 )
/*****************************************************************/
{
    uint64          value;
    uint64          left;
    uint64          right;
    int             tmp;
    DATA_TYPE       const_type;

    if( op1 != NULL ) {
        left = LongValue64( front, op1 );
    } else {
        Set64ValZero( left );
    }
    right = LongValue64( front, op2 );
    if( tree->op.opr == OPR_CMP ) {
        const_type = TYP_INT;
        tmp = U64Cmp( &left, &right );
        switch( tree->op.u1.cc ) {
        case CC_EQ:
            tree->op.u2.long_value = ( tmp == 0 );
            break;
        case CC_NE:
            tree->op.u2.long_value = ( tmp != 0 );
            break;
        case CC_GT:
            tree->op.u2.long_value = ( tmp > 0 );
            break;
        case CC_LE:
            tree->op.u2.long_value = ( tmp <= 0 );
            break;
        case CC_GE:
            tree->op.u2.long_value = ( tmp >= 0 );
            break;
        case CC_LT:
            tree->op.u2.long_value = ( tmp < 0 );
            break;
        }
    } else {
        const_type = tree->u.expr_type->decl_type;
        value = DoOp64( left, tree->op.opr, right, false );
        if( const_type  == TYP_ULONG64 ) {
            tree->op.u2.long64_value = value;
        } else {
            tree->op.u2.ulong_value = U64Low( value );
        }
    }
    tree->op.opr = OPR_PUSHINT;
    tree->op.u1.const_type = const_type;
    tree->left = NULL;
    tree->right = NULL;
    FreeExprNode( front, op1 );
    FreeExprNode( front, op2 );
    return( 1 );
}


static int DoSignedOp64( FrontRun& front, TREEPTR op1, TREEPTR tree, TREEPTR op2 )
/***************************************************************/
{
    int64           value;
    int64           left;
    int64           right;
    int             tmp;
    DATA_TYPE       const_type;

    if( op1 != NULL ) {
        left = LongValue64( front, op1 );
    } else {
        Set64ValZero( left );
    }
    right = LongValue64( front, op2 );
    if( tree->op.opr == OPR_CMP ) {
        const_type = TYP_INT;
        tmp = I64Cmp( &left, &right );
        switch( tree->op.u1.cc ) {
        case CC_EQ:
            tree->op.u2.long_value = ( tmp == 0 );
            break;
        case CC_NE:
            tree->op.u2.long_value = ( tmp != 0 );
            break;
        case CC_GT:
            tree->op.u2.long_value = ( tmp > 0 );
            break;
        case CC_LE:
            tree->op.u2.long_value = ( tmp <= 0 );
            break;
        case CC_GE:
            tree->op.u2.long_value = ( tmp >= 0 );
            break;
        case CC_LT:
            tree->op.u2.long_value = ( tmp < 0 );
            break;
        }
    } else {
        const_type = tree->u.expr_type->decl_type;
        value = DoOp64( left, tree->op.opr, right, true );
        if( const_type  == TYP_LONG64 ) {
            tree->op.u2.long64_value = value;
        } else {
            tree->op.u2.long_value = static_cast<signed_32>(U64Low( value ));
        }
    }
    tree->op.opr = OPR_PUSHINT;
    tree->op.u1.const_type = const_type;
    tree->left = NULL;
    tree->right = NULL;
    FreeExprNode( front, op1 );
    FreeExprNode( front, op2 );
    return( 1 );
}

static void CastFloatValue( FrontRun& front, TREEPTR leaf, DATA_TYPE newtype )
{
    FLOATVAL    *flt;
    char        *endptr;
    long_double ld;

    if( leaf->op.opr == OPR_PUSHFLOAT ) {
        flt = leaf->op.u2.float_value;
        if( flt->len == 0 ) {           // if contains binary value
            ld = flt->ld;
        } else {
            __Strtold( flt->string, &ld, &endptr );
        }
    } else {    // integer
        switch( leaf->op.u1.const_type ) {
        case TYP_LONG64:
            ld.u.value = static_cast<double>(static_cast<int_64>(leaf->op.u2.long64_value.u._64[0]));
            break;
        case TYP_ULONG64:
            /*
             * temporary fix for missing uint_64 -> double conversion in OW code generator for RISC
             * it is valid for two's complement integers
             */
            ld.u.value = static_cast<double>(static_cast<int_64>(leaf->op.u2.ulong64_value.u._64[0]));
            if( static_cast<int_64>(leaf->op.u2.ulong64_value.u._64[0]) < 0 ) {
                ld.u.value += U64_DOUBLE_CORRECTION;
            }
            break;
        case TYP_CHAR:
        case TYP_SHORT:
        case TYP_INT:
        case TYP_LONG:
            /*
             * signed types
             */
            ld.u.value = static_cast<double>(leaf->op.u2.long_value);
            break;
        default:
            /*
             * unsigned types
             */
            ld.u.value = static_cast<double>(static_cast<int_64>(leaf->op.u2.ulong_value));
            break;
        }
        flt = static_cast<FLOATVAL *>(CMemAlloc( front, sizeof( FLOATVAL ) ));
        leaf->op.u2.float_value = flt;
        leaf->op.opr = OPR_PUSHFLOAT;
    }
    leaf->op.u1.const_type = newtype;
    switch( newtype ) {
    case TYP_FLOAT:
        ld.u.value = static_cast<float>(ld.u.value);
        break;
    case TYP_DOUBLE:
        break;
    }
    flt->len = 0;
    flt->type = newtype;
    flt->ld = ld;
    flt->string[0] = '\0';
}


void MakeBinaryFloat( FrontRun& front, TREEPTR opnd )
{
    FLOATVAL    *flt;
    char        *endptr;
    long_double ld;

    if( opnd->op.opr == OPR_PUSHINT ) {
        CastFloatValue( front, opnd, TYP_DOUBLE );
    }
    flt = opnd->op.u2.float_value;
    if( flt->len != 0 ) {
        __Strtold( flt->string, &ld, &endptr );
        if( flt->type == TYP_FLOAT ) {
            ld.u.value = static_cast<float>(ld.u.value);
        } else if( flt->type == TYP_DOUBLE ) {
        }
        flt->ld = ld;
        flt->len = 0;
        flt->string[0] = '\0';
    }
}


static int FltCmp( ld_stk_ptr ld1, ld_stk_ptr ld2 )
{
    if( ld1->u.value == ld2->u.value )
        return( 0 );
    if( ld1->u.value <  ld2->u.value )
        return( -1 );
    return( 1 );
}


static int DoFloatOp( FrontRun& front, TREEPTR op1, TREEPTR tree, TREEPTR op2 )
/************************************************************/
{
    int         value;
    int         cond;
    long_double ld1;
    long_double ld2;
    long_double result;
    TYPEPTR     typ1;
    TYPEPTR     typ2;

    /*
     * load ld1 and ld2 from op1 and op2
     */
    MakeBinaryFloat( front, op2 );
    ld2 = op2->op.u2.float_value->ld;
    typ2 = TypeOf( op2 );
    if( op1 != NULL ) {                 // if not unary op
        MakeBinaryFloat( front, op1 );
        ld1 = op1->op.u2.float_value->ld;
        typ1 = TypeOf( op1 );
    } else {
        ld1.u.value = 0;
        typ1 = TypeOf( op2 );           // default to same type
    }

    switch( tree->op.opr ) {
    case OPR_CMP:
        cond = FltCmp( &ld1, &ld2 );
        switch( tree->op.u1.cc ) {
        case CC_EQ:
            value = (cond == 0);
            break;
        case CC_NE:
            value = (cond != 0);
            break;
        case CC_GT:
            value = (cond > 0);
            break;
        case CC_GE:
            value = (cond >= 0);
            break;
        case CC_LT:
            value = (cond < 0);
            break;
        case CC_LE:
            value = (cond <= 0);
            break;
        default:
            assert( 0 );
            value = 0;
            break;
        }
        tree->op.opr = OPR_PUSHINT;
        tree->op.u2.ulong_value = value;
        tree->op.u1.const_type = TYP_INT;
        tree->u.expr_type = GetType( front, TYP_INT );
        tree->left = NULL;
        tree->right = NULL;
        FreeExprNode( front, op1 );
        FreeExprNode( front, op2 );
        return( 1 );
    case OPR_ADD:
        result.u.value = ld1.u.value + ld2.u.value;
        break;
    case OPR_SUB:
        result.u.value = ld1.u.value - ld2.u.value;
        break;
    case OPR_MUL:
        result.u.value = ld1.u.value * ld2.u.value;
        break;
    case OPR_DIV:
        if( ld2.u.value == 0.0 ) {
            result.u.value = 0.0;
        } else {
            result.u.value = ld1.u.value / ld2.u.value;
        }
        break;
    case OPR_NEG:
        result.u.value = - ld2.u.value;
        break;
    default:
        return( 0 );
    }
    /*
     * The expression type must obey the usual arithmetic conversions.
     */
    tree->op.opr = OPR_PUSHFLOAT;
    tree->op.u2.float_value = op2->op.u2.float_value;
    tree->op.u2.float_value->ld = result;
    tree->op.u1.const_type = TYP_DOUBLE;
    tree->u.expr_type = GetType( front, BinExprType( typ1, typ2 ) );
    tree->left = NULL;
    tree->right = NULL;
    FreeExprNode( front, op1 );
    /*
     * we reused op2->op.u2.float_value, so change op2->op.opr so that
     * FreeExprNode doesn't try to free op2->op.u2.float_value
     */
    op2->op.opr = OPR_NOP;
    FreeExprNode( front, op2 );
    return( 1 );
}

static int_32 LongValue( FrontRun& front, TREEPTR leaf )
{
    int_32      value;
    FLOATVAL    *flt;
    char        *endptr;
    long_double ld;

    switch( leaf->op.u1.const_type ) {
    case TYP_CHAR:
        value = static_cast<signed char>(leaf->op.u2.ulong_value);
        break;
    case TYP_UCHAR:
        value = static_cast<unsigned char>(leaf->op.u2.ulong_value);
        break;
    case TYP_SHORT:
        value = static_cast<target_short>(leaf->op.u2.ulong_value);
        break;
    case TYP_USHORT:
        value = static_cast<target_ushort>(leaf->op.u2.ulong_value);
        break;
    case TYP_INT:
        value = static_cast<target_int>(leaf->op.u2.ulong_value);
        break;
    case TYP_UINT:
        value = static_cast<target_uint>(leaf->op.u2.ulong_value);
        break;
    case TYP_LONG:
        value = static_cast<target_long>(leaf->op.u2.ulong_value);
        break;
    case TYP_ULONG:
    case TYP_POINTER:
        value = leaf->op.u2.ulong_value;
        break;
    case TYP_LONG64:
        value = static_cast<target_long>(U64Low( leaf->op.u2.ulong64_value ));
        break;
    case TYP_ULONG64:
        value = U64Low( leaf->op.u2.ulong64_value );
        break;
    case TYP_FLOAT:
    case TYP_DOUBLE:
    case TYP_LONG_DOUBLE:
        flt = leaf->op.u2.float_value;
        if( flt->len == 0 ) {
            ld = flt->ld;
        } else {
            __Strtold( flt->string, &ld, &endptr );
        }
        CMemFree( front, flt );
        value = static_cast<int_32>(ld.u.value);
        break;
    default:
        value = 0;
        break;
    }
    return( value );
}


void CastConstValue( FrontRun& front, TREEPTR leaf, DATA_TYPE newtyp )
{
    int_32      val32;
    int64       val64;
    DATA_TYPE   oldtyp;

    oldtyp = leaf->op.u1.const_type;

    if( (newtyp == TYP_DOUBLE || newtyp == TYP_FLOAT || newtyp == TYP_LONG_DOUBLE)
     && (oldtyp == TYP_DOUBLE || oldtyp == TYP_FLOAT || oldtyp == TYP_LONG_DOUBLE) ) {
        CastFloatValue( front, leaf, newtyp );  // float to float
        return;
    } else if( newtyp == TYP_LONG64 || newtyp == TYP_ULONG64 ) {
        val64 = LongValue64( front, leaf );
        leaf->op.u2.ulong64_value = val64;
    } else if( newtyp == TYP_BOOL ) {
        leaf->op.u2.ulong_value = IsConstantZero( front, leaf ) ? 0 : 1;
        newtyp = TYP_UCHAR;
    } else {
        val32 = LongValue( front, leaf );
        switch( newtyp ) {
        case TYP_CHAR:
            leaf->op.u2.ulong_value = static_cast<signed char>(val32);
            break;
        case TYP_UCHAR:
            leaf->op.u2.ulong_value = static_cast<unsigned char>(val32);
            break;
        case TYP_SHORT:
            leaf->op.u2.ulong_value = static_cast<target_short>(val32);
            break;
        case TYP_USHORT:
            leaf->op.u2.ulong_value = static_cast<target_ushort>(val32);
            break;
        case TYP_INT:
            leaf->op.u2.ulong_value = static_cast<target_int>(val32);
            break;
        case TYP_UINT:
            leaf->op.u2.ulong_value = static_cast<target_uint>(val32);
            break;
        case TYP_LONG:
            leaf->op.u2.ulong_value = val32;
            break;
        case TYP_ULONG:
            leaf->op.u2.ulong_value = static_cast<target_ulong>(val32);
            break;
        case TYP_POINTER:
            leaf->op.u2.ulong_value = static_cast<target_ulong>(val32);
            break;
        case TYP_FLOAT:
        case TYP_DOUBLE:
        case TYP_LONG_DOUBLE:
            CastFloatValue( front, leaf, newtyp );
            return;
        default:
            return;
        }
    }
    leaf->op.opr = OPR_PUSHINT;
    leaf->op.u1.const_type = newtyp;
}

void CastConstNode( FrontRun& front, TREEPTR leaf, TYPEPTR newtyp )
{
    CastConstValue( front, leaf, newtyp->decl_type );
    if( newtyp->decl_type == TYP_POINTER ) {
        leaf->op.flags = OpFlags( newtyp->u.p.decl_flags );
        /*
         * This really ought to be in CastConstValue, but that
         * function can't figure out the exact pointer size
         */
        if ( TypeSize( front, newtyp ) == TARGET_SHORT ) {
            leaf->op.u2.ulong_value = static_cast<target_ushort>(leaf->op.u2.ulong_value);
        }
    }
}

static bool IsConstantZero( FrontRun& front, TREEPTR tree )
{
    if( tree->op.opr == OPR_PUSHINT ) {
        return( CheckZeroConstant( front, tree ) );
    } else {
        FLOATVAL    *flt;
        char        *endptr;
        long_double ld;
        long_double ldzero;

        assert( tree->op.opr == OPR_PUSHFLOAT );
        flt = tree->op.u2.float_value;
        if( flt->len == 0 ) {           // if contains binary value
            ld = flt->ld;
        } else {
            __Strtold( flt->string, &ld, &endptr );
        }
        ldzero.u.value = 0;
        return( FltCmp( &ld, &ldzero ) == 0 );
    }
}


bool ChoiceNeedsConvert( TYPEPTR from, TYPEPTR to )
/*
 * The part of a ? b : c that is left when a is a constant has its own type, not that of the
 * whole: it has to be converted when both are numbers and not of one type.
 */
{
    const auto number = []( TYPEPTR typ ) { return( typ->decl_type >= TYP_BOOL && typ->decl_type <= TYP_LONG_DOUBLE ); };

    SkipTypedefs( from );
    SkipTypedefs( to );
    return( number( from ) && number( to ) && from->decl_type != to->decl_type );
}


static void FoldQuestionTree( FrontRun& front, TREEPTR tree )
{
    TYPEPTR     typ;
    TREEPTR     node;
    TREEPTR     true_part;
    TREEPTR     false_part;
    op_flags    ops;

    node = tree->right;                 // point to OPR_COLON node
    true_part = node->left;
    false_part = node->right;
    FreeExprNode( front, node );
    if( IsConstantZero( front, tree->left ) ) {
        node = false_part;              // want false_part
        FreeExprTree( front, true_part );
    } else {
        node = true_part;               // want true_part
        FreeExprTree( front, false_part );
    }
    ops = tree->op.flags;
    typ = tree->u.expr_type;
    FreeExprNode( front, tree->left );
    if( ChoiceNeedsConvert( node->u.expr_type, typ ) ) {
        if( IsConstLeaf( node ) ) {
            CastConstNode( front, node, typ );
            node->u.expr_type = typ;
        } else {
            tree->op.opr = OPR_CONVERT;
            tree->op.flags = OPFLAG_NONE;
            tree->op.u2.result_type = typ;
            tree->left = NULL;
            tree->right = node;
            return;
        }
    }
    *tree = *node;
    node->op.opr = OPR_NOP;
    FreeExprNode( front, node );
    if( ops & OPFLAG_RVALUE ) {
        if( tree->op.opr == OPR_PUSHADDR ) {
          tree->op.opr = OPR_PUSHSYM;
          ops &= ~OPFLAG_RVALUE;
        }
        tree->op.flags = ops;
    }
}


static bool FoldableTree( FrontRun& front, TREEPTR tree )
{
    TREEPTR     opnd;
    TYPEPTR     typ;
    unsigned    offset;

    switch( tree->op.opr ) {
    case OPR_ADD:
    case OPR_SUB:
    case OPR_MUL:
    case OPR_DIV:
    case OPR_CMP:
    case OPR_MOD:
    case OPR_OR:
    case OPR_AND:
    case OPR_XOR:
    case OPR_RSHIFT:
    case OPR_LSHIFT:
    case OPR_OR_OR:
    case OPR_AND_AND:
        return( IsConstLeaf( tree->left ) && IsConstLeaf( tree->right ) );
    case OPR_NEG:
    case OPR_COM:
    case OPR_NOT:
        return( IsConstLeaf( tree->right ) );
    case OPR_CONVERT:
        opnd = tree->right;
        if( IsConstLeaf( opnd ) ) {
            typ = tree->u.expr_type;
            CastConstNode( front, opnd, typ );
            *tree = *opnd;
            tree->u.expr_type = typ;
            opnd->op.opr = OPR_NOP;
            FreeExprNode( front, opnd );
        }
        break;
    case OPR_RETURN:
        opnd = tree->right;
        if( IsConstLeaf( opnd ) ) {
            CastConstNode( front, opnd, tree->u.expr_type );
        }
        break;
    case OPR_COMMA:
        opnd = tree->left;
        if( IsConstLeaf( opnd ) ) {
            FreeExprNode( front, opnd );
            opnd = tree->right;
            *tree = *opnd;
            opnd->op.opr = OPR_NOP;
            FreeExprNode( front, opnd );
        }
        break;
    case OPR_QUESTION:
        opnd = tree->left;
        if( opnd->op.opr == OPR_ADDROF
          && (opnd->right->op.opr == OPR_PUSHADDR || opnd->right->op.opr == OPR_PUSHSYM) ) {
            SYM_ENTRY   sym;

            SymGet( front, &sym, opnd->right->op.u2.sym_handle );
            if( sym.attribs.stg_class != SC_AUTO && sym.attribs.stg_class != SC_REGISTER ) {
                /*
                 * &(static object) is known to be non-zero
                 * replace it by a 1
                 */
                FreeExprNode( front, opnd->right );
                FreeExprNode( front, opnd );
                tree->left = UIntLeaf( front, 1 );
                opnd = tree->left;
            }
        }
        if( IsConstLeaf( opnd ) ) {
            FoldQuestionTree( front, tree );
        }
        break;
    case OPR_ADDROF:                    // look for offsetof() pattern
        offset = 0;
        opnd = tree->right;
        while( opnd->op.opr == OPR_DOT ) {
            offset += opnd->right->op.u2.long_value;
            opnd = opnd->left;
        }
        if( opnd->op.opr == OPR_ARROW ) {
            offset += opnd->right->op.u2.long_value;
            opnd = opnd->left;
            if( opnd->op.opr == OPR_PUSHINT ) {
                offset += opnd->op.u2.long_value;
                opnd = tree->right;
                tree->op.opr = OPR_PUSHINT;
                tree->op.u2.long_value = offset;
                tree->op.u1.const_type = TYP_UINT;
                tree->u.expr_type = GetType( front, TYP_UINT );
                tree->right = NULL;
                FreeExprTree( front, opnd );
            }
        }
        break;
#if _CPU == 8086
    /*
     * The :> operator is currently only folded for 16-bit targets. The
     * folding itself can handle 16:32 pointers, but other places in cfe
     * and cg don't understand larger than 32-bit pointer constants.
     */
    case OPR_FARPTR:
        if( IsConstLeaf( tree->left ) && IsConstLeaf( tree->right ) ) {
            uint64      seg_val;
            uint64      off_val;
            uint64      value;

            seg_val = LongValue64( front, tree->left );
            off_val = LongValue64( front, tree->right );
            U64ShiftL( &value, &seg_val, TARGET_NEAR_POINTER * CHAR_BIT );
            U64Or( tree->op.u2.ulong64_value, value, off_val );
            tree->op.opr = OPR_PUSHINT;
            tree->op.u1.const_type = TYP_POINTER;
            tree->op.flags |= OPFLAG_FARPTR;
            tree->left = NULL;
            tree->right = NULL;
            FreeExprNode( front, tree->left );
            FreeExprNode( front, tree->right );
        }
        break;
#endif
    default:
        break;
    }
    return( false );
}

typedef enum {
    SIGNED_INT,
    UNSIGNED_INT,
    SIGNED_INT64,
    UNSIGNED_INT64,
    FLOATING,
    NOT_A_NUMBER
} arithmetic_type;

static arithmetic_type ArithmeticType( DATA_TYPE decl_type )
{
    switch( decl_type ) {
    case TYP_CHAR:
    case TYP_SHORT:
    case TYP_INT:
    case TYP_LONG:
        return( SIGNED_INT );
    case TYP_LONG64:
        return( SIGNED_INT64 );
    case TYP_UCHAR:
    case TYP_USHORT:
    case TYP_UINT:
    case TYP_ULONG:
    case TYP_POINTER:
        return( UNSIGNED_INT );
    case TYP_ULONG64:
        return( UNSIGNED_INT64 );
    case TYP_FLOAT:
    case TYP_DOUBLE:
    case TYP_LONG_DOUBLE:
        return( FLOATING );
    }
    return( NOT_A_NUMBER );
}


static void CheckOpndValues( FrontRun& front, TREEPTR tree )
/******************************************
 * Check values of constant operands of certain operators. Needs to be done
 * after all sub-trees are folded (the checked operands may be result of
 * constant folding) but before potentially constant folding the examined
 * operator.
 */
{
    TYPEPTR             r_type;
    TREEPTR             opnd;
    arithmetic_type     con;

    if( tree->checked )
        return;

    switch( tree->op.opr ) {
    case OPR_LSHIFT:
    case OPR_RSHIFT:
    case OPR_LSHIFT_EQUAL:
    case OPR_RSHIFT_EQUAL:
        if( IsConstLeaf( tree->right ) ) {
            bool        shift_too_big = false;
            bool        shift_negative = false;
            unsigned    max_shift;

            opnd = tree->right;
            r_type = opnd->u.expr_type;
            con = ArithmeticType( r_type->decl_type );
            /*
             * shift arguments undergo integral promotion; 'char c = 1 << 10;'
             * is not undefined, though it will overflow
             */
            max_shift = SizeOfArg( front, GetType( front, TYP_INT ) );
            if( max_shift < SizeOfArg( front, tree->left->u.expr_type ) )
                max_shift = SizeOfArg( front, tree->left->u.expr_type );
            max_shift *= 8;
            switch( con ) {
            case SIGNED_INT:
              {
                if( opnd->op.u2.long_value < 0 ) {
                    shift_negative = true;
                } else if( opnd->op.u2.ulong_value >= max_shift ) {
                    shift_too_big = true;
                }
              } break;
            case SIGNED_INT64:
              {
                int64       right;

                right = LongValue64( front, opnd );
                if( I64isNeg( right ) ) {
                    shift_negative = true;
                } else {
                    if( U64CmpU32( right, max_shift ) >= 0 ) {
                        shift_too_big = true;
                    }
                }
              } break;
            case UNSIGNED_INT:
                if( opnd->op.u2.ulong_value >= max_shift )
                    shift_too_big = true;
                break;
            case UNSIGNED_INT64:
              {
                uint64      right;

                right = LongValue64( front, opnd );
                if( U64CmpU32( right, max_shift ) >= 0 ) {
                    shift_too_big = true;
                }
              } break;
            default:
                /*
                 * Not supposed to happen!
                 */
                break;
            }
            if( shift_negative ) {
                CWarn1( front, ERR_SHIFT_AMOUNT_NEGATIVE );
            } else if( shift_too_big ) {
                CWarn1( front, ERR_SHIFT_AMOUNT_TOO_BIG );
            }
        }
        break;
    case OPR_DIV:
    case OPR_MOD:
        if( IsConstLeaf( tree->right ) ) {
            bool    zero_divisor = false;

            opnd = tree->right;
            r_type = opnd->u.expr_type;
            con = ArithmeticType( r_type->decl_type );

            switch( con ) {
            case SIGNED_INT:
            case UNSIGNED_INT:
                if( opnd->op.u2.long_value == 0 )
                    zero_divisor = true;
                break;
            case SIGNED_INT64:
            case UNSIGNED_INT64:
                if( CheckZeroConstant( front, opnd ) )
                    zero_divisor = true;
                break;
            case FLOATING:
                /*
                 * Should we warn here? Floating-point division by zero is
                 * not necessarily undefined...
                 */
                break;
            default:
                /*
                 * Not supposed to happen?
                 */
                break;
            }
            if( zero_divisor ) {
                CWarn1( front, ERR_DIV_BY_ZERO );
            }
        }
        break;
    default:
        break;
    }
    tree->checked = true;
}


void DoConstFold( FrontRun& front, TREEPTR tree )
{
    DATA_TYPE   decl_type;

    CheckOpndValues( front, tree );
    if( FoldableTree( front, tree ) ) {
        arithmetic_type     con;

        if( tree->op.opr == OPR_CMP ) {
            decl_type = tree->op.u2.compare_type->decl_type;
        } else {
            decl_type = tree->u.expr_type->decl_type;
        }
        con = ArithmeticType( decl_type );
        switch( con ) {
        case SIGNED_INT:
            DoSignedOp( front, tree->left, tree, tree->right );
            break;
        case SIGNED_INT64:
            DoSignedOp64( front, tree->left, tree, tree->right );
            break;
        case UNSIGNED_INT:
            DoUnSignedOp( front, tree->left, tree, tree->right );
            break;
        case UNSIGNED_INT64:
            DoUnSignedOp64( front, tree->left, tree, tree->right );
            break;
        case FLOATING:
            DoFloatOp( front, tree->left, tree, tree->right );
            break;
        }
    }
}


void FoldExprTree( FrontRun& front, TREEPTR tree )
{
    WalkExprTree( front, tree, NoOp, NoOp, NoOp, DoConstFold );
}
