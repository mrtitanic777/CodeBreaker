/****************************************************************************
*
*                            Open Watcom Project
*
* Copyright (c) 2002-2025 The Open Watcom Contributors. All Rights Reserved.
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
* Description:  Perform peephole optimizations.
*
****************************************************************************/


/*
 * - collapse adjacent BIT operations (AND,OR)
 * - collapse adjacent integral ADD,SUB operations
 * - collapse adjacent integral MUL operations
 */

#include "_cgstd.h"
#include "coderep.h"
#include "indvars.h"
#include "score.h"
#include "zoiks.h"
#include "data.h"
#include "makeins.h"
#include "namelist.h"
#include "peepopt.h"
#include "redefby.h"
#include "insdead.h"
#include "optimize.h"
#include "inssched.h"
#include "backrun.hpp"


inline int &Op2Value( instruction *ins ) { return ( (ins)->operands[1]->c.lo.u.int_value ); }





namespace {

/* the statics of this file, one set for each run of the compiler */
/* (struct PeepoptState: peepopt_state.h) */

}  // namespace



static  bool    InsChangeable( BackRun& back, instruction *ins, name *new_op, name **op )
/************************************************************************/
{
    if( back.peepopt.AfterRegAlloc ) {
        return( ChangeIns( back, ins, new_op, op, CHANGE_GEN | CHANGE_CHECK ) );
    }
    return( true );
}

static  void    InsReset( BackRun& back, instruction *ins )
/******************************************/
{
    if( back.peepopt.AfterRegAlloc ) {
        ResetGenEntry( back, ins );
    }
}

static  bool    MergeTwo( BackRun& back, instruction *a, instruction *b, int_32 value )
/**********************************************************************/
{
    name        *cons;
    name        *old_res_a;
    name        *old_res_b;

    cons = AllocS32Const( back, value );
    if( a->result == b->result ) {
        /*
         * A op X -> A     A op f(X,Y) -> A
         * A op Y -> A
         */
        if( InsChangeable( back, a, cons, &a->operands[1] ) ) {
            a->operands[1] = cons;
            ResetGenEntry( back, a );
            FreeIns( back, b );
            return( true );
        }
    } else if( a->operands[0] == b->operands[0] ) {
        /*
         * A op X -> A     A op f(X,Y) -> B
         * A op Y -> B     A op X      -> A
         * becomes
         *
         * This could be bad if we had something like
         *      A op X -> A
         *      USE( B )
         *      A op Y -> B
         * which can occur quite frequently after register allocation,
         * so we make sure all instructions between a and b are
         * InsOrderDependant with b.
         */
        instruction *ins;

        for( ins = a->head.next; ins != b; ins = ins->head.next ) {
            if( InsOrderDependant( back, ins, b ) )
                return( false );
            if( ins->head.opcode == OP_BLOCK ) {
                Zoiks( back, ZOIKS_111 );
            }
        }

        if( InsChangeable( back, a, b->result, &a->result ) &&
            InsChangeable( back, b, a->operands[0], &b->result ) ) {
            old_res_a = a->result;
            old_res_b = b->result;
            a->result = b->result;
            b->result = a->operands[0];
            if( InsChangeable( back, a, cons, &a->operands[1] ) &&
                InsChangeable( back, b, a->operands[1], &b->operands[1] ) ) {
                b->operands[1] = a->operands[1];
                a->operands[1] = cons;
                ResetGenEntry( back, a );
                ResetGenEntry( back, b );
                return( true );
            } else {
                /*
                 * retreat! retreat!
                 */
                a->result = old_res_a;
                b->result = old_res_b;
            }
        }
    } else if( b->operands[0] != a->operands[0] || b->operands[1] != cons ) {
        /*
         * A op X -> B     A op X      -> B
         * B op Y -> C     A op f(X,Y) -> C
         */
        if( InsChangeable( back, b, a->operands[0], &b->operands[0] ) &&
            InsChangeable( back, b, cons, &b->operands[1] ) ) {
            b->operands[0] = a->operands[0];
            b->operands[1] = cons;
            ResetGenEntry( back, b );
            return( true );
        }
    }
    return( false );
}

static  ONE_OP  DoAdd;
static  bool    DoAdd( BackRun& back, instruction *a, instruction *b )
/*****************************************************/
{
    return( MergeTwo( back, a, b, Op2Value( a ) + Op2Value( b ) ) );
}


static  ONE_OP  DoMul;
static  bool    DoMul( BackRun& back, instruction *a, instruction *b )
/*****************************************************/
{
    return( MergeTwo( back, a,b, Op2Value( a ) * Op2Value( b ) ) );
}


static  ONE_OP  DoAnd;
static  bool    DoAnd( BackRun& back, instruction *a, instruction *b )
/*****************************************************/
{
    return( MergeTwo( back, a,b, Op2Value( a ) & Op2Value( b ) ) );
}


static  ONE_OP  DoOr;
static  bool    DoOr( BackRun& back, instruction *a, instruction *b )
/****************************************************/
{
    return( MergeTwo( back, a,b, Op2Value( a ) | Op2Value( b ) ) );
}


static TWO_OP AndOr;
static bool AndOr( BackRun& back, instruction *and_ins, instruction *or_ins )
/************************************************************/
{
    int_32      new_and;
    name        *mask;

    if( and_ins->operands[0] != and_ins->result )
        return( false );
    if( or_ins->operands[0] != or_ins->result )
        return( false );
    new_and = Op2Value( and_ins ) & ~Op2Value( or_ins );
    if( new_and == Op2Value( and_ins ) )
        return( false );
    mask = AllocS32Const( back, new_and );
    if( !InsChangeable( back, and_ins, mask, &and_ins->operands[1] ) )
        return( false );
    and_ins->operands[1] = mask;
    InsReset( back, and_ins );
    return( true );
}


static TWO_OP OrAnd;
static bool OrAnd( BackRun& back, instruction *or_ins, instruction *and_ins )
/************************************************************/
{
    int_32      new_or;
    int_32      or_;
    int_32      and_;
    name        *mask;

    if( or_ins->operands[0] != or_ins->result )
        return( false );
    if( and_ins->operands[0] != and_ins->result )
        return( false );
    or_ = Op2Value( or_ins );
    and_ = Op2Value( and_ins );
    if( ( and_ & or_ ) == and_ ) { // the AND bits are a subset of the OR bits
        or_ins->operands[0] = AllocS32Const( back, and_ );
        or_ins->num_operands = 1;
        or_ins->head.opcode = OP_MOV;
        or_ins->table = NULL;
        InsReset( back, or_ins );
        FreeIns( back, and_ins );
        return( true );
    } else {
        new_or = or_ & and_;
        if( new_or == Op2Value( or_ins ) )
            return( false );
        mask = AllocS32Const( back, new_or );
        if( !InsChangeable( back, or_ins, mask, &or_ins->operands[1] ) )
            return( false );
        or_ins->operands[1] = mask;
        InsReset( back, or_ins );
        return( true );
    }
}


static THREE_OP OrAndOr;
static bool OrAndOr( BackRun& back, instruction *a, instruction *b )
/***************************************************/
{
    int_32      and_val;
    name        *mask;

    if( a->result != b->result )
        return( false );
    a->head.opcode = OP_AND;
    b->head.opcode = OP_OR;
    and_val = Op2Value( a ) & Op2Value( b );
    mask = AllocS32Const( back, and_val );
    if( InsChangeable( back, a, b->operands[1], &a->operands[1] ) &&
        InsChangeable( back, b, mask, &b->operands[1] ) ) {
        a->operands[1] = b->operands[1];
        b->operands[1] = mask;
        a->table = b->table = NULL;
        InsReset( back, a );
        InsReset( back, b );
        return( true );
    }
    /*
     * Put things back the way they were
     */
    a->head.opcode = OP_OR;
    b->head.opcode = OP_AND;
    return( false );
}


static THREE_OP AndOrAnd;
static bool AndOrAnd( BackRun& back, instruction *a, instruction *b )
/****************************************************/
{
    int_32      or_val;
    name        *mask;

    if( a->result != b->result )
        return( false );
    a->head.opcode = OP_OR;
    b->head.opcode = OP_AND;
    or_val = Op2Value( a ) | Op2Value( b );
    mask = AllocS32Const( back, or_val );
    if( InsChangeable( back, a, b->operands[1], &a->operands[1] ) &&
        InsChangeable( back, b, mask, &b->operands[1] ) ) {
        a->operands[1] = b->operands[1];
        b->operands[1] = mask;
        a->table = b->table = NULL;
        InsReset( back, a );
        InsReset( back, b );
        return( true );
    }
    /*
     * Put things back the way they were
     */
    a->head.opcode = OP_AND;
    b->head.opcode = OP_OR;
    return( false );
}


static  bool    DoRShift( BackRun& back, instruction *a, instruction *b )
/********************************************************/
{
    if( a->type_class != b->type_class )
        return( false );
    return( DoAdd( back, a, b ) );
}


static  bool    DoLShift( BackRun& back, instruction *a, instruction *b )
/********************************************************/
{
    return( DoAdd( back, a, b ) );
}


static TWO_OP LRShift;
static bool LRShift( BackRun& back, instruction *a, instruction *b )
/***************************************************/
{
    /* unused parameters */ (void)a; (void)b;

    return( false );
}


static TWO_OP RLShift;
static bool RLShift( BackRun& back, instruction *a, instruction *b )
/***************************************************/
{
    /* unused parameters */ (void)a; (void)b;

    return( false );
}


static THREE_OP Nop3;
static bool Nop3( BackRun& back, instruction *a, instruction *b )
/************************************************/
{
    /* unused parameters */ (void)a; (void)b;

    return( false );
}


static bool SameOpWithConst( instruction *ins, instruction *next )
/****************************************************************/
{
    name        *op;

    if( ins->result != next->operands[0] )
        return( false );
    op = next->operands[1];
    if( op->n.class_ != N_CONSTANT )
        return( false );
    if( op->c.const_type != CONS_ABSOLUTE )
        return( false );
    return( true );
}


static bool OpConst( instruction *ins )
/*************************************/
{
    name        *op;

    if( ins->num_operands != 2 )
        return( false );
    op = ins->operands[1];
    if( op->n.class_ != N_CONSTANT )
        return( false );
    if( op->c.const_type != CONS_ABSOLUTE )
        return( false );
    if( !IsIntegral( ins->type_class ) )
        return( false );
    return( true );
}


static  instruction     *FindInsPair( BackRun& back, instruction *ins,
                                     instruction **stopper,
                                     bool *pchange, opcode_defs opcode,
                                     opcode_defs opcode2,
                                     ONE_OP *oprtn )
/*****************************************************************/
{
    instruction         *next;

    if( stopper != NULL )
        *stopper = NULL;
    for( next = ins->head.next; next->head.opcode != OP_BLOCK; next = next->head.next ) {
        if( next->head.opcode == opcode && SameOpWithConst( ins, next ) ) {
            if( oprtn( back, ins, next ) ) {
                *pchange = true;
                return( ins );
            }
        }
        if( InsOrderDependant( back, ins, next ) ) {
            if( stopper != NULL && next->head.opcode == opcode2 &&
                SameOpWithConst( ins, next ) ) {
                *stopper = next;
            }
            return( ins->head.next );
        }
    }
    return( ins->head.next );
}


static instruction *FindInsTriple( BackRun& back, instruction *ins, bool *pchange,
                                   opcode_defs opcode1, opcode_defs opcode2,
                                   ONE_OP *op1rtn, ONE_OP *op2rtn,
                                   TWO_OP *op12rtn, THREE_OP *op121rtn )
/**********************************************************************/
{
    bool        change;
    instruction *ins2;
    instruction *ins3;
    instruction *next;

    change = false;
    next = FindInsPair( back, ins, &ins2, &change, opcode1, opcode2, op1rtn );
    if( change ) {
        *pchange = true;
        return( next );
    } else if( ins2 != NULL ) {
        FindInsPair( back, ins2, &ins3, &change, opcode2, opcode1, op2rtn );
        if( change ) {
            *pchange = true;
            return( ins );
        }
        if( ins3 == NULL ) {
            if( op12rtn( back, ins, ins2 ) ) {
                *pchange = true;
                return( ins );
            }
            return( next );
        }
        if( op121rtn( back, ins, ins2 ) ) {
            *pchange = true;
            return( ins );
        }
        return( ins->head.next );
    }
    return( next );
}


static instruction *AddOpt( BackRun& back, instruction *ins, bool *pchange )
/***********************************************************/
{
    return( FindInsPair( back, ins, NULL, pchange, OP_ADD, OP_NOP, DoAdd ) );
}

static instruction *SubOpt( BackRun& back, instruction *ins, bool *pchange )
/***********************************************************/
{
    /*
     * DoAdd will work fine for subtracts
     */
    return( FindInsPair( back, ins, NULL, pchange, OP_SUB, OP_NOP, DoAdd ) );
}


static instruction *MulOpt( BackRun& back, instruction *ins, bool *pchange )
/***********************************************************/
{
    return( FindInsPair( back, ins, NULL, pchange, OP_MUL, OP_NOP, DoMul ) );
}


static instruction *OrOpt( BackRun& back, instruction *ins, bool *pchange )
/**********************************************************/
{
    return( FindInsTriple( back, ins, pchange, OP_OR, OP_AND,
                           DoOr, DoAnd, OrAnd, OrAndOr ) );
}


static instruction *AndOpt( BackRun& back, instruction *ins, bool *pchange )
/***********************************************************/
{
    return( FindInsTriple( back, ins, pchange, OP_AND, OP_OR,
                           DoAnd, DoOr, AndOr, AndOrAnd ) );
}


static instruction *LShiftOpt( BackRun& back, instruction *ins, bool *pchange )
/**************************************************************/
{
    return( FindInsTriple( back, ins, pchange, OP_LSHIFT, OP_RSHIFT,
                           DoLShift, DoRShift, LRShift, Nop3 ) );
}


static instruction *RShiftOpt( BackRun& back, instruction *ins, bool *pchange )
/**************************************************************/
{
    return( FindInsTriple( back, ins, pchange, OP_RSHIFT, OP_LSHIFT,
                           DoRShift, DoLShift, RLShift, Nop3 ) );
}

static bool DoArithmeticOps( BackRun& back, instruction *ins, bool *change, instruction **n )
/****************************************************************************/
{
    instruction *next;

    if( ins->type_class == I8 || ins->type_class == U8 )
        return( false );
    if( !OpConst( ins ) )
        return( false );
    switch( ins->head.opcode ) {
    case OP_ADD:
        next = AddOpt( back, ins, change );
        break;
    case OP_SUB:
        next = SubOpt( back, ins, change );
        break;
    case OP_MUL:
        next = MulOpt( back, ins, change );
        break;
    case OP_AND:
        next = AndOpt( back, ins, change );
        break;
    case OP_OR:
        next = OrOpt( back, ins, change );
        break;
    case OP_LSHIFT:
        next = LShiftOpt( back, ins, change );
        break;
    case OP_RSHIFT:
        next = RShiftOpt( back, ins, change );
        break;
    default:
        return( false );
    }
    *n = next;
    return( true );
}

static bool KeepsValue( BackRun& back, type_class_def from, type_class_def by, type_class_def to )
/***********************************************************************************************
    Is "from" converted to "to" the same without "by" between them?
    CodeBreaker, 2026-12-28: a signed number made a wider one without a sign, and that a wider one still
    (I1 -> U2 -> I4), was taken for the signed one made wider (I1 -> I4): its upper bits are zeros, not signs.
*/
{
    if( from >= CP || by >= CP )
        return( true );             /* only numbers without a fraction have a sign bit to copy */
    if( to < CP && back.data.TypeClassSize[to] <= back.data.TypeClassSize[by] )
        return( true );             /* nothing above "by" is asked for */
    if( back.data.TypeClassSize[from] == back.data.TypeClassSize[by] )
        return( from == by );
    return( from == U1 || from == U2 || from == U4 || from == U8 || by == I1 || by == I2 || by == I4 || by == I8 );
}

static bool DoConversionOps( BackRun& back, instruction *ins, bool *change, instruction **n )
/****************************************************************************/
{
    instruction *next;

    /* unused parameters */ (void)n;

    switch( ins->head.opcode ) {
    case OP_CONVERT:
    case OP_PTR_TO_NATIVE:
    case OP_PTR_TO_FOREIGN:
        break;
    default:
        return( false );
    }
    next = ins->head.next;
    if( IsReDefinedBy( back, ins, ins->operands[0] ) )
        return( false );       // BBB - cnv U2 U1 [eax] -> ax
    for( ; next->head.opcode != OP_BLOCK; next = next->head.next ) {
        if( IsReDefinedBy( back, next, ins->result ) )
            return( false );
        if( IsReDefinedBy( back, next, ins->operands[0] ) )
            return( false );
        if( ins->head.opcode == OP_CONVERT && next->head.opcode == OP_CONVERT ) {
            if( ins->result == next->operands[0] &&
                ins->type_class == next->base_type_class ) {
                /*
                 * change (cnv i1 -> i2; cnv i2 -> i4) into
                 *        (cnv i1 -> i2; cnv i1 -> i4) and let dead code take care of
                 * the first ins if it is not needed
                 *
                 * pointer conversions are too dangerous to fold
                 */
                if( IsPointerClass( next->type_class ) || IsPointerClass( next->base_type_class ) )
                    return( false );
                if( IsPointerClass( ins->type_class ) )
                    return( false );
                /*
                 * watch for converting down - bad to fold
                 */
                if( ins->type_class < ins->base_type_class )
                    return( false );
                if( !KeepsValue( back, ins->base_type_class, ins->type_class, next->type_class ) )
                    return( false );
                next->base_type_class = ins->base_type_class;
                next->operands[0] = ins->operands[0];
                if( next->operands[0]->n.class_ == N_TEMP ) {
                    next->operands[0]->t.temp_flags &= ~CAN_STACK;
                }
                /*
                 * in case we are in register allocator
                 */
                next->table = NULL;
                *change = true;
                return( true );
            }
        }
        if( ( ins->head.opcode == OP_PTR_TO_NATIVE && next->head.opcode == OP_PTR_TO_FOREIGN ) ||
            ( ins->head.opcode == OP_PTR_TO_FOREIGN && next->head.opcode == OP_PTR_TO_NATIVE ) ) {
            if( ins->result == next->operands[0] ) {
                next->operands[0] = ins->operands[0];
                next->head.opcode = OP_MOV;
                next->table = NULL;
                *change = true;
                return( true );
            }
        }
    }
    return( false );
}

static bool ReferencedBy( BackRun& back, instruction *ins, name *op )
/******************************************************/
{
    opcnt       i;
    name        *curr;

    if( OpIsCall( ins->head.opcode ) ) {
        if( IsVisibleToCall( back, ins, op, false ) ) {
            return( true );
        }
    }
    /*
     * this should only be called for index names and USE_ADDRESS temps
     */
    for( i = 0; i < ins->num_operands; i++ ) {
        curr = ins->operands[i];
        /*
         * assume anything which looks at memory uses op
         */
        if( curr->n.class_ == N_INDEXED ||
            curr->n.class_ == N_MEMORY )
            return( true );
        if( SameThing( curr, op ) ) {
            return( true );
        }
    }
    return( false );
}

static bool DoMemWrites( BackRun& back, instruction *ins, bool *change, instruction **n )
/************************************************************************/
{
    instruction *next;

    /* unused parameters */ (void)n;

    if( ins->result != NULL ) {
        switch( ins->result->n.class_ ) {
        case N_TEMP:
            if( ( ins->result->v.usage & USE_ADDRESS ) == 0 )
                break;
            /* fall down */
        case N_INDEXED:
        case N_MEMORY:
            if( SideEffect( back, ins ) )
                return( false );
            for( next = ins->head.next; next->head.opcode != OP_BLOCK; next = next->head.next ) {
                if( ReferencedBy( back, next, ins->result ) )
                    break;
                if( IsReDefinedBy( back, next, ins->result ) ) {
                    if( next->result == ins->result ) {
                        *change = true;
                        FreeIns( back, ins );
                        return( true );
                    }
                    break;
                }
            }
        }
    }
    return( false );
}

bool PeepOptBlock( BackRun& back, block *blk, bool after_reg_alloc )
/***************************************************/
{
    instruction *ins;
    instruction *next;
    bool        change;

    change = false;
    back.peepopt.AfterRegAlloc = after_reg_alloc;
    for( ins = blk->ins.head.next; ins->head.opcode != OP_BLOCK; ins = next ) {
        next = ins->head.next;
        if( VolatileIns( ins ) )
            continue;
        if( DoArithmeticOps( back, ins, &change, &next ) )
            continue;
        if( DoConversionOps( back, ins, &change, &next ) )
            continue;
        if( DoMemWrites( back, ins, &change, &next ) ) {
            continue;
        }
    }
    return( change );
}

bool PeepOpt( BackRun& back, block *start, block *(*func)(BackRun&, block *, void *parm), void *parm, bool after_reg_alloc )
/*************************************************************************************************/
{
    block       *blk;
    bool        change;

    change = false;
    for( blk = start; blk != NULL; blk = func( back, blk, parm ) ) {
        change |= PeepOptBlock( back, blk, after_reg_alloc );
    }
    return( change );
}
