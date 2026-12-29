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
* Description:  WHEN YOU FIGURE OUT WHAT THIS FILE DOES, PLEASE
*               DESCRIBE IT HERE!
*
****************************************************************************/

#include "build/x86masm/base.h"
#include "build/x86masm/asmglob.h"
#include "build/x86masm/asmfixup.h"
#include "build/x86masm/directiv.h"
#include "build/x86masm/mangle.h"
#include "build/x86masm/run.h"

namespace cb_wasm {

static const char * const FPPatchName[] = {
    #define pick_fp(enum,name,alt_name,win,alt_win,others,alt_others) name,
    #include "build/x86cc/support/fppatche.h"
    #undef pick_fp
};

static const char * const FPPatchAltName[] = {
    #define pick_fp(enum,name,alt_name,win,alt_win,others,alt_others) alt_name,
    #include "build/x86cc/support/fppatche.h"
    #undef pick_fp
};

void add_frame()
/*********************
 * determine the frame and frame datum for the fixup
 */
{
    asmfixup    *fixup;

    if( run().Parse_Pass != PASS_1 ) {
        fixup = run().InsFixups[run().Opnd_Count];
        if( fixup == nullptr )
            return;
        fixup->frame = run().Frame;
    }
}

static void append_to_fixup_list_end( asmfixup *fixup )
/******************************************************
 * add new fixup to the end of list
 */
{
    fixup->next_loc = nullptr;
    if( run().FixupList.head == nullptr ) {
        run().FixupList.head = fixup;
    } else {
        run().FixupList.tail->next_loc = fixup;
    }
    run().FixupList.tail = fixup;
}

asmfixup *AddFixup( asm_sym_handle sym, fixup_types fixup_type, fixup_options fixup_option )
/*******************************************************************************************
 * put the correct target offset into the link list when forward reference of
 * relocatable is resolved;
 */
{
    asmfixup    *fixup;

    switch( run().Code->info.token ) {
    case T_CMPS:
    case T_LODS:
    case T_MOVS:
    case T_OUTS:
    case T_INS:
    case T_SCAS:
    case T_STOS:
    case T_XLAT:
        return( nullptr );
    }

    fixup = MemAllocSafe( sizeof( asmfixup ) );
    fixup->external = false;
    fixup->fixup_loc = AsmCodeAddress;
    fixup->sym = sym;
    fixup->u_offset = sym->offset;
    if( run().Modend ) {
        fixup->fixup_seg = nullptr;
    } else {
        fixup->fixup_seg = GetCurrSeg();
    }
    fixup->frame = run().Frame;                   // this is just a guess
    fixup->next = sym->fixup;
    sym->fixup = fixup;
    fixup->fixup_type = fixup_type;
    fixup->fixup_option = fixup_option;
    run().InsFixups[run().Opnd_Count] = fixup;
    return( fixup );
}

#define SkipFixup() \
    fixup->next = sym->fixup; \
    sym->fixup = fixup

static bool DoPatch( asm_sym_handle sym, asmfixup *fixup )
/********************************************************/
{
    std::int32_t                disp;
    std::int32_t                max_disp;
    unsigned            size;
    dir_node_handle     seg;

    /*
     * all relative fixups should occure only at first pass and they signal
     * forward references they must be removed after patching or
     * skiped ( next processed as normal fixup )
     */
    seg = GetSeg( sym );
    if( seg == nullptr || fixup->fixup_seg != seg ) {
        /*
         * can't backpatch if fixup location is in diff seg than symbol
         */
        SkipFixup();
        return( RC_OK );
    }
    if( run().Parse_Pass == PASS_1 ) {
        if( sym->mem_type == MT_FAR && fixup->fixup_option == OPTJ_CALL ) {
            /*
             * convert far call to near, only at first pass
             */
            run().PhaseError = true;
            sym->offset++;
            AsmByte( 0 );
            MemFree( fixup );
            return( RC_OK );
        } else if( sym->mem_type == MT_NEAR ) {
            /*
             * near forward reference, only at first pass
             */
            switch( fixup->fixup_type ) {
            case FIX_RELOFF32:
            case FIX_RELOFF16:
                MemFree( fixup );
                return( RC_OK );
            }
        }
    }
    size = 0;
    switch( fixup->fixup_type ) {
    case FIX_RELOFF32:
        size = 2;
        /* fall through */
    case FIX_RELOFF16:
        size++;
        /* fall through */
    case FIX_RELOFF8:
        size++;
        /*
         * calculate the displacement
         */
        disp = fixup->u_offset + AsmCodeAddress - fixup->fixup_loc - size;
        max_disp = (1UL << ((size * 8)-1)) - 1;
        if( disp > max_disp || disp < -(max_disp + 1) ) {
            run().PhaseError = true;
            switch( size ) {
            case 1:
                switch( fixup->fixup_option ) {
                case OPTJ_EXPLICIT:
                    AsmError( JUMP_OUT_OF_RANGE );
                    sym->fixup = nullptr;
                    return( RC_ERROR );
                case OPTJ_EXTEND:
                    sym->offset++;
                    AsmByte( 0 );
                    /* fall through */
                case OPTJ_JXX:
                    sym->offset++;
                    AsmByte( 0 );
                    /* fall through */
                default:
                    if( run().Code->use32 ) {
                        sym->offset += 2;
                        AsmByte( 0 );
                        AsmByte( 0 );
                    }
                    sym->offset++;
                    AsmByte( 0 );
                    break;
                }
                break;
            case 2:
            case 4:
                AsmWarn( 4, JUMP_OUT_OF_RANGE );
                break;
            }
        }
        MemFree( fixup );
        break;
    default:
        SkipFixup();
        break;
    }
    return( RC_OK );
}

bool BackPatch( asm_sym_handle sym )
/*****************************
 * patching for forward reference labels in Jmp/Call instructions;
 * call only when a new label appears;
 */
{
    asmfixup    *fixup;
    asmfixup    *next;

    fixup = sym->fixup;
    sym->fixup = nullptr;
    for( ; fixup != nullptr; fixup = next ) {
        next = fixup->next;
        if( DoPatch( sym, fixup ) ) {
            return( RC_ERROR );
        }
    }
    return( RC_OK );
}

void mark_fixupp( OPNDTYPE determinant, operand_idx index )
/**********************************************************
 * this routine marks the correct target offset and data record address for
 * FIXUPP record;
 */
{
    asmfixup    *fixup;

    fixup = run().InsFixups[index];
    if( fixup != nullptr ) {
        fixup->fixup_loc = AsmCodeAddress;
        // fixup->offset = Code->data[index];
        // Code->data[index] = 0; // fixme
        if( fixup->fixup_type != FIX_SEG ) {
            run().Code->data[index] += fixup->u_offset;
        }
        /*
         * put the offset in the location instead of attaching it to the fixup
         */

        switch( determinant ) {
        case OP_I16:
        case OP_J32:
            switch( fixup->fixup_type ) {
            case FIX_OFF32:
                fixup->fixup_type = FIX_OFF16;
                break;
            case FIX_PTR32:
                fixup->fixup_type = FIX_PTR16;
                break;
            }
            break;
        case OP_I32:
        case OP_J48:
            switch( fixup->fixup_type ) {
            case FIX_OFF16:
                fixup->fixup_type = FIX_OFF32;
                break;
            case FIX_PTR16:
                fixup->fixup_type = FIX_PTR32;
                break;
            }
            break;
        }
    }
}

bool store_fixup( operand_idx index )
/************************************
 * Store the fixup information in a OMF output fixup record
 */
{
    asmfixup    *fixup;

    if( run().Parse_Pass == PASS_1 )
        return( RC_OK );
    if( run().InsFixups[index] == nullptr )
        return( RC_OK );
    fixup = run().InsFixups[index];
    if( fixup == nullptr )
        return( RC_ERROR );
    /*
     * add new fixup to the end of list
     */
    append_to_fixup_list_end( fixup );
    return( RC_OK );
}

static bool MakeFpFixup( const char *patch_name )
/***********************************************/
{
    dir_node_handle dir;
    asmfixup        *fixup;

    for( dir = run().Tables[TAB_FPPATCH].head; dir != nullptr; dir = dir->next ) {
        if( strcmp( dir->sym.name, patch_name ) == 0 ) {
            break;
        }
    }
    if( dir == nullptr ) {
        dir = AllocD( patch_name );
        if( dir != nullptr ) {
            dir_init( dir, TAB_FPPATCH );
            GetSymInfo( &dir->sym );
            dir->sym.offset = 0;
            dir->sym.referenced = true;
            dir->sym.mem_type = MT_FAR;
            SetMangler( &dir->sym, GetMangler( "N" ), WASM_LANG_NONE );
        }
    }
    if( dir != nullptr ) {
        if( run().Parse_Pass != PASS_1 ) {
            fixup = MemAllocSafe( sizeof( asmfixup ) );
            fixup->external = false;
            fixup->fixup_loc = AsmCodeAddress;
            fixup->fixup_seg = nullptr;
            fixup->sym = &dir->sym;
            fixup->u_offset = 0;
            fixup->frame = nullptr;
            fixup->next = dir->sym.fixup;
            dir->sym.fixup = fixup;
            fixup->fixup_type = FIX_FPPATCH;
            fixup->fixup_option = OPTJ_NONE;
            /*
             * add new fixup to the end of list
             */
            append_to_fixup_list_end( fixup );
        }
        return( RC_OK );
    }
    return( RC_ERROR );
}

bool AddFPPatchAndFixups( fp_patches patch )
/******************************************/
{
    const char  *patch_name;

    patch_name = FPPatchName[patch];
    if( MakeFpFixup( patch_name ) )
        return( RC_ERROR );
    if( patch == FPP_WAIT ) {
        AsmCodeByte( OP_NOP );
    } else {
        AsmCodeByte( OP_WAIT );
        patch_name = FPPatchAltName[patch];
        if( patch_name != nullptr ) {
            return( MakeFpFixup( patch_name ) );
        }
    }
    return( RC_OK );
}

}  // namespace cb_wasm
