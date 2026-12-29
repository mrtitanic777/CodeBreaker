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
* Description:  Assembler symbol table management.
*
****************************************************************************/

#include "build/x86masm/base.h"
#include "build/x86masm/asmglob.h"
#include "build/x86masm/directiv.h"
#include "build/x86masm/omfqueue.h"
#include "build/x86masm/queues.h"
#include "build/x86masm/hash.h"
#include "build/x86masm/asmstruc.h"
#include "build/x86masm/shared.h"
#include "build/x86masm/run.h"

namespace cb_wasm {

namespace {

// What this file keeps for a run.
struct State {
    asm_sym_handle   sym_table[ HASH_TABLE_SIZE ] = { nullptr };
    unsigned         AsmSymCount;    /* Number of symbols in table */
    dir_node_handle  PurgedMacroList = nullptr;
};

State& state() { return Run::part<State>(); }

}  // namespace

static char             const dots[] = " . . . . . . . . . . . . . . . .";

static char *InitAsmSym( asm_sym_handle sym, const char *name )
/*************************************************************/
{

    sym->name = MemStrdupSafe( name );
    sym->next = nullptr;
    sym->fixup = nullptr;
    sym->segment = nullptr;
    sym->offset = 0;
    sym->is_public = false;
    sym->referenced = false;
    sym->langtype = WASM_LANG_NONE;
    sym->first_size = 0;
    sym->first_length = 0;
    sym->total_size = 0;
    sym->total_length = 0;
    sym->count = 0;
    sym->mangler = nullptr;
    sym->state = SYM_UNDEFINED;
    sym->mem_type = MT_EMPTY;
    return( sym->name );
}

static asm_sym_handle AllocASym( const char *name )
/*************************************************/
{
    asm_sym_handle  sym;

    sym = MemAllocSafe( sizeof( dir_node ) );
    if( InitAsmSym( sym, name ) == nullptr ) {
        MemFree( sym );
        return( nullptr );
    }
    ((dir_node_handle)sym)->next = nullptr;
    ((dir_node_handle)sym)->prev = nullptr;
    ((dir_node_handle)sym)->line_num = 0;
    ((dir_node_handle)sym)->e.seginfo = nullptr;
    return( sym );
}

static asm_sym_handle *AsmFind( const char *name )
/*************************************************
 * find a symbol in the symbol table, return NULL if not found
 */
{
    asm_sym_handle  *sym;

    sym = &state().sym_table[hashpjw( name )];
    for( ; *sym != nullptr; sym = &((*sym)->next) ) {
        if( run().Options.symbols_nocasesensitive ) {
            if( compare_no_case( name, (*sym)->name ) == 0 ) {
                break;
            }
        } else {
            if( strcmp( name, (*sym)->name ) == 0 ) {
                break;
            }
        }
    }
    return( sym );
}

static asm_sym_handle FindLocalLabel( const char *name )
/******************************************************/
{
    label_list  *curr;

    for( curr = run().CurrProc->e.procinfo->labels.head; curr != nullptr; curr = curr->next ) {
        if( strcmp( curr->sym->name, name ) == 0 ) {
            return( curr->sym );
        }
    }
    return( nullptr );
}

static bool AddLocalLabel( asm_sym_handle sym )
/*********************************************/
{
    label_list  *label;
    proc_info   *info;

    if( ( sym->state != SYM_UNDEFINED )
      && ( run().Parse_Pass == PASS_1 ) ) {
        AsmErr( SYMBOL_PREVIOUSLY_DEFINED, sym->name );
        return( RC_ERROR );
    } else {
        sym->state = SYM_INTERNAL;
        sym->mem_type = MT_SHORT;
    }
    info = run().CurrProc->e.procinfo;
    label = MemAllocSafe( sizeof( label_list ) );
    label->label = nullptr;
    label->size = 0;
    label->replace = nullptr;
    label->factor = 0;
    label->sym = sym;
    label->is_register = false;
    /*
     * add to the end of list
     */
    label->next = nullptr;
    if( info->labels.head == nullptr ) {
        info->labels.head = label;
    } else {
        info->labels.tail->next = label;
    }
    info->labels.tail = label;

    return( RC_OK );
}

asm_sym_handle AsmLookup( const char *name )
/******************************************/
{
    asm_sym_handle  *sym_ptr;
    asm_sym_handle  sym;
    asm_sym_handle  structure;

    if( strlen( name ) > MAX_ID_LEN ) {
        AsmError( LABEL_TOO_LONG );
        return nullptr;
    }
    if( run().Options.mode & MODE_TASM ) {
        if( run().Options.locals_len ) {
            if( strncmp( name, run().Options.locals_prefix, run().Options.locals_len ) == 0
              && name[run().Options.locals_len] != '\0' ) {
                if( run().CurrProc == nullptr ) {
                    AsmError( LOCAL_LABEL_OUTSIDE_PROC );
                    return( nullptr );
                }
                sym = FindLocalLabel( name );
                if( sym == nullptr ) {
                    sym = AllocASym( name );
                    if( sym != nullptr) {
                        if( AddLocalLabel( sym ) ) {
                            return( nullptr );
                        }
                    }
                }
                return( sym );
            }
        }
    }
    if( run().Options.mode & MODE_IDEAL ) {
        if( run().Definition.struct_depth != 0 ) {
            structure = &run().Definition.curr_struct->sym;
            sym = FindStructureMember( structure, name );
            if( sym == nullptr )
                return( AllocASym( name ) );
            return sym;
        }
    }
    sym_ptr = AsmFind( name );
    sym = *sym_ptr;
    if( sym != nullptr ) {
        /* current address operator */
        if( IS_SYM_COUNTER( name ) )
            GetSymInfo( sym );
        return( sym );
    }

    sym = AllocASym( name );
    if( sym != nullptr ) {
        sym->next = *sym_ptr;
        *sym_ptr = sym;

        ++state().AsmSymCount;
        if( IS_SYM_COUNTER( name ) ) {
            GetSymInfo( sym );
            sym->state = SYM_INTERNAL;
            sym->mem_type = MT_NEAR;
            return( sym );
        }
    } else {
        AsmError( NO_MEMORY );
    }
    return( sym );
}

void FreeASym( asm_sym_handle sym )
/*********************************/
{
    asmfixup    *fixup;

    --state().AsmSymCount;
    for( ; (fixup = sym->fixup) != nullptr; ) {
        sym->fixup = fixup->next;
        MemFree( fixup );
    }
    MemFree( sym->name );
    MemFree( sym );
}

bool AsmChangeName( const char *old, const char *added )
/****************************************************/
{
    asm_sym_handle  *sym_ptr;
    asm_sym_handle  sym;

    sym_ptr = AsmFind( old );
    if( *sym_ptr != nullptr ) {
        sym = *sym_ptr;
        *sym_ptr = sym->next;
        MemFree( sym->name );
        sym->name = MemStrdupSafe( added );
        sym_ptr = AsmFind( added );
        if( *sym_ptr != nullptr )
            return( true );

        sym->next = *sym_ptr;
        *sym_ptr = sym;
    }
    return( false );
}

void AsmSetMandatoryName( asm_sym_handle sym, const char *name )
/**************************************************************/
{
    if( run().Options.symbols_nocasesensitive ) {
        if( strcmp( sym->name, name ) != 0 ) {
            MemFree( sym->name );
            sym->name = MemStrdupSafe( name );
        }
    }
}

void AsmTakeOut( const char *name )
/*********************************/
{
    asm_sym_handle  sym;
    asm_sym_handle  *sym_ptr;

    sym_ptr = AsmFind( name );
    if( *sym_ptr != nullptr ) {
        /* found it -- so take it out */
        sym = *sym_ptr;
        *sym_ptr = sym->next;
        /*
         * Also unlink from the per-type Tables[] queue (dir_node next/prev).
         * dir_fini/FreeASym only removed it from the hash chain; without this
         * the freed node stays on Tables[TAB_MACRO] and a later symbol added to
         * that queue writes through the dangling link -> use-after-free.  This
         * is what corrupted the heap when a purged macro (e.g. the VMM DDK's
         * Equate_Service in Control_Dispatch) was redefined on a later pass.
         */
        dir_reset( (dir_node_handle)sym );
        dir_fini( (dir_node_handle)sym );
        FreeASym( sym );
    }
    return;
}

/*
 * PURGE-of-macro across passes.
 *
 * wasm persists the symbol table across passes and skips include-guarded
 * includes on pass 2 (VMM.INC wraps its whole body in `ifndef _VMM_ ... endif`,
 * and _VMM_ stays defined from pass 1).  A macro PURGEd during pass 1 -- e.g.
 * the DDK's Control_Dispatch, purged by End_Control_Dispatch -- would then be
 * gone on pass 2 and never redefined, so its pass-2 re-invocation failed with a
 * spurious syntax error.  MASM re-scans and re-defines each pass, so the macro
 * is present at the same source point on every pass.
 *
 * To match that, PURGE stashes the macro (fully intact) instead of freeing it,
 * and AsmRestorePurgedMacros() re-links every stashed macro at the start of the
 * next pass.  The source then re-purges it at the same point, so each pass sees
 * an identical macro environment.  The stash link reuses sym->next (the hash
 * chain link, free once the node is off the hash) -- distinct from the dir_node
 * next/prev used by the Tables[] type queue.
 */

void AsmPurgeMacro( const char *name )
/************************************/
{
    asm_sym_handle  sym;
    asm_sym_handle  *sym_ptr;

    sym_ptr = AsmFind( name );
    if( *sym_ptr != nullptr ) {
        sym = *sym_ptr;
        *sym_ptr = sym->next;                           /* unlink hash chain */
        dir_reset( (dir_node_handle)sym );              /* unlink Tables queue */
        --state().AsmSymCount;
        sym->next = (asm_sym_handle)state().PurgedMacroList;    /* stash (reuse hash link) */
        state().PurgedMacroList = (dir_node_handle)sym;
    }
    return;
}

void AsmResetPassConstants()
/*********************************
 * Remove user EQU/= constants at the start of a pass so the source re-scan
 * re-establishes them in order, matching MASM (which rebuilds symbols each
 * pass).  Without this a constant defined partway through the source persists
 * across passes and changes an IFDEF that runs earlier on a later pass -- e.g.
 * `Create_VKD_Service_Table' (set in the driver body) is already defined when
 * the external `Begin_Service_Table' in the driver's own .inc runs on pass 2,
 * so that invocation wrongly takes the create path and the service table is
 * emitted twice.  Constants live only in the hash table (dir_init does not queue
 * TAB_CONST), so this walks the hash buckets, not Tables[TAB_CONST].
 */
{
    unsigned        b;
    asm_sym_handle  sym;
    asm_sym_handle  nxt;

    for( b = 0; b < HASH_TABLE_SIZE; b++ ) {
        for( sym = state().sym_table[b]; sym != nullptr; sym = nxt ) {
            dir_node_handle dir;

            nxt = sym->next;
            dir = (dir_node_handle)sym;
            /*
             * Only non-redefinable EQU constants (Create_..., _VMM_, flag bits):
             * these are the stable config/guard symbols whose persistence across
             * passes changes an earlier IFDEF.  Redefinable `=' constants (e.g.
             * ??_CUR_CODE_SEG, Num_*_Services, running counters) are per-pass
             * state that macros manage while a pass runs -- leave them alone.
             */
            if( sym->state == SYM_CONST
              && !dir->e.constinfo->predef
              && !dir->e.constinfo->redefine
              && dir->e.constinfo->main_file ) {
                AsmTakeOut( sym->name );
            }
        }
    }
    return;
}

void AsmRestorePurgedMacros()
/*********************************/
{
    dir_node_handle dir;
    dir_node_handle nxt;
    asm_sym_handle  sym;
    asm_sym_handle  *sym_ptr;

    for( dir = state().PurgedMacroList; dir != nullptr; dir = nxt ) {
        sym = (asm_sym_handle)dir;
        nxt = (dir_node_handle)sym->next;
        sym_ptr = AsmFind( sym->name );
        if( *sym_ptr == nullptr ) {
            sym->next = *sym_ptr;                       /* NULL */
            *sym_ptr = sym;                             /* re-link hash chain */
            ++state().AsmSymCount;
            dir_requeue( dir );                         /* re-link Tables queue */
        } else {
            /* redefined again in the meantime -- discard the stashed copy */
            dir_fini( dir );
            FreeASym( sym );
        }
    }
    state().PurgedMacroList = nullptr;
    return;
}

static asm_sym_handle AsmSymAdd( asm_sym_handle sym )
/***************************************************/
{
    asm_sym_handle  *location;

    location = AsmFind( sym->name );

    if( *location != nullptr ) {
        /* we already have one */
        AsmError( SYMBOL_ALREADY_DEFINED );
        return( nullptr );
    }

    sym->next = *location;
    *location = sym;
    ++state().AsmSymCount;
    return( sym );
}

dir_node_handle AllocD( const char *name )
/*****************************************
 * Create directive symbol
 */
{
    dir_node_handle dir;

    dir = (dir_node_handle)AllocASym( name );
    if( dir == nullptr )
        AsmError( NO_MEMORY );
    return( dir );
}

asm_sym_handle AllocDSym( const char *name )
/*******************************************
 * Create directive symbol and insert it into
 * the global symbol table
 */
{
    asm_sym_handle  added;

    added = AllocASym( name );
    if( added != nullptr ) {
        /*
         * add it into the global symbol table
         */
        return( AsmSymAdd( added ) );
    }
    AsmError( NO_MEMORY );
    return( added );
}

asm_sym_handle AsmGetSymbol( const char *name )
/*********************************************/
{
    asm_sym_handle  *sym_ptr;
    asm_sym_handle  structure;

    if( run().Options.mode & MODE_IDEAL ) {
        if( name[0] == '@'
          && name[1] == '@' ) {
            if( run().CurrProc == nullptr ) {
                AsmError( LOCAL_LABEL_OUTSIDE_PROC );
                return( nullptr );
            }
            return( FindLocalLabel( name ) );
        }
        if( run().Definition.struct_depth != 0 ) {
            structure = &run().Definition.curr_struct->sym;
            return( FindStructureMember( structure, name ) );
        }
    }
    sym_ptr = AsmFind( name );
    if( ( *sym_ptr != nullptr )
      && IS_SYM_COUNTER( name ) )
        GetSymInfo( *sym_ptr );
    return( *sym_ptr );
}

void AsmSymInit()
/*********************/
{
    AsmLookup( "$" );    // create "$" symbol for current segment counter
}

void AsmSymFini()
/*********************/
{
    asm_sym_handle  sym;
    unsigned        i;
    asm_sym_handle  next;

    FreeAllQueues();

    /* now free the symbol table */
    for( i = 0; i < HASH_TABLE_SIZE; i++ ) {
        for( sym = state().sym_table[i]; sym != nullptr; sym = next ) {
            next = sym->next;
            dir_fini( (dir_node_handle)sym );
            FreeASym( sym );
        }
    }

}

static int compare_fn( const void *p1, const void *p2 )
/*****************************************************/
{
    const asm_sym_handle    sym1 = *(const asm_sym_handle *)p1;
    const asm_sym_handle    sym2 = *(const asm_sym_handle *)p2;

    return( strcmp( sym1->name, sym2->name ) );
}

static asm_sym_handle *SortAsmSyms()
/****************************************/
{
    asm_sym_handle  *syms;
    asm_sym_handle  sym;
    unsigned        i;
    unsigned        j;

    syms = MemAllocSafe( state().AsmSymCount * sizeof( asm_sym * ) );
    /* copy symbols to table */
    for( i = j = 0; i < HASH_TABLE_SIZE; i++ ) {
        for( sym = state().sym_table[i]; sym != nullptr; sym = sym->next ) {
            syms[j++] = sym;
        }
    }
    /* sort 'em */
    qsort( syms, state().AsmSymCount, sizeof( asm_sym * ), compare_fn );
    return( syms );
}

static const char *get_seg_align( seg_info *seg )
/***********************************************/
{
    switch( seg->align ) {
    case ALIGN_ABS:
    case ALIGN_BYTE:
        return( "Byte " );
    case ALIGN_WORD:
        return( "Word " );
    case ALIGN_DWORD:
        return( "DWord" );
    case ALIGN_PARA:
        return( "Para " );
    case ALIGN_PAGE:
        return( "Page " );
    case ALIGN_4KPAGE:
        return( "4K   " );
    default:
        return( "?    " );
    }
}

static const char *get_seg_combine( seg_info *seg )
/*************************************************/
{
    switch( seg->combine ) {
    case COMB_INVALID:
        return( "Private " );
    case COMB_STACK:
        return( "Stack   " );
    case COMB_ADDOFF:
        return( "Public  " );
    default:
        return( "?       " );
    }
}

static void log_segment( asm_sym_handle sym, asm_sym_handle group )
/*****************************************************************/
{
    if( sym->state == SYM_SEG ) {
        dir_node_handle dir = (dir_node_handle)sym;
        seg_info        *seg = dir->e.seginfo;

        if( seg->group == group ) {
            LstMsg( "%s %s        ", sym->name, dots + strlen( sym->name ) + 1 );
            if( seg->use32 ) {
                LstMsg( "32 Bit   %08X ", seg->current_loc );
            } else {
                LstMsg( "16 Bit   %04X     ", seg->current_loc );
            }
            LstMsg( "%s   %s", get_seg_align( seg ), get_seg_combine( seg ) );
            LstMsg( "'%s'\n", seg->class_name->name );
        }
    }
}

static void log_group( asm_sym_handle *syms, asm_sym_handle sym )
/***************************************************************/
{
    unsigned        i;

    if( sym->state == SYM_GRP ) {
        LstMsg( "%s %s        ", sym->name, dots + strlen( sym->name ) + 1 );
        LstMsg( "GROUP\n" );
        for( i = 0; i < state().AsmSymCount; ++i ) {
            log_segment( syms[i], sym );
        }
    }
}

static const char *get_sym_type( asm_sym_handle sym )
/***************************************************/
{
    switch( sym->mem_type ) {
    case MT_BYTE:
        return( "Byte   " );
    case MT_WORD:
        return( "Word   " );
    case MT_DWORD:
        return( "DWord  " );
    case MT_QWORD:
        return( "QWord  " );
    case MT_FWORD:
        return( "FWord  " );
    case MT_NEAR:
        return( "L Near " );
    case MT_FAR:
        return( "L Far  " );
    default:
        return( "?      " );
    }
}

static const char *get_proc_type( asm_sym_handle sym )
/****************************************************/
{
    switch( sym->mem_type ) {
    case MT_NEAR:
        return( "P Near " );
    case MT_FAR:
        return( "P Far  " );
    default:
        return( "       " );
    }
}

static const char *get_sym_lang( asm_sym_handle sym )
/***************************************************/
{
    switch( sym->langtype ) {
    case WASM_LANG_C:
        return( "C" );
    case WASM_LANG_BASIC:
        return( "BASIC" );
    case WASM_LANG_FORTRAN:
        return( "FORTRAN" );
    case WASM_LANG_PASCAL:
        return( "PASCAL" );
    case WASM_LANG_WATCOM_C:
        return( "WATCOM_C" );
    case WASM_LANG_STDCALL:
        return( "STDCALL" );
    case WASM_LANG_SYSCALL:
        return( "SYSCALL" );
    default:
        return( "" );
    }
}

static const char *get_sym_seg_name( asm_sym_handle sym )
/*******************************************************/
{
    if( sym->segment != nullptr ) {
        return( sym->segment->name );
    } else {
        return( "No Seg" );
    }
}

static void log_symbol( asm_sym_handle sym )
/******************************************/
{
    if( sym->state == SYM_CONST ) {
        dir_node_handle dir = (dir_node_handle)sym;
        const_info      *constinfo = dir->e.constinfo;

        LstMsg( "%s %s        ", sym->name, dots + strlen( sym->name ) + 1 );
        if( constinfo->count
          && constinfo->tokens[0].token_class != TC_NUM ) {
            LstMsg( "Text     %s\n", constinfo->tokens[0].string_ptr );
        } else {
            LstMsg( "Number   %04Xh\n", ( constinfo->count ) ? constinfo->tokens[0].u.value : 0 );
        }
    } else if( sym->state == SYM_INTERNAL
      && !IS_SYM_COUNTER( sym->name ) ) {
        LstMsg( "%s %s        ", sym->name, dots + strlen( sym->name ) + 1 );
        LstMsg( "%s  %04X     ", get_sym_type( sym ), sym->offset );
        LstMsg( "%s\t", get_sym_seg_name( sym ) );
        if( sym->is_public ) {
            LstMsg( "Public " );
        }
        LstMsg( "%s", get_sym_lang( sym ) );
        LstMsg( "\n" );
    } else if( sym->state == SYM_EXTERNAL ) {
        LstMsg( "%s %s        ", sym->name, dots + strlen( sym->name ) + 1 );
        LstMsg( "%s  %04X     ", get_sym_type( sym ), sym->offset );
        LstMsg( "%s\t", get_sym_seg_name( sym ) );
        LstMsg( "External " );
        LstMsg( "%s", get_sym_lang( sym ) );
        LstMsg( "\n" );
    }
}

static void log_proc( asm_sym_handle sym )
/****************************************/
{
    if( sym->state == SYM_PROC ) {
        LstMsg( "%s %s        ", sym->name, dots + strlen( sym->name ) + 1 );
        LstMsg( "%s  %08X ", get_proc_type( sym ), sym->offset );
        LstMsg( "%s\t", get_sym_seg_name( sym ) );
        LstMsg( "Length= %08X ", sym->total_size );
        if( sym->is_public ) {
            LstMsg( "Public " );
        } else {
            LstMsg( "Private " );
        }
        LstMsg( "%s", get_sym_lang( sym ) );
        LstMsg( "\n" );
    }
}

void WriteListing()
/***********************/
{
    asm_sym_handle  *syms;
    unsigned        i;

    if( !run().Options.write_listing ) {
        return; // no point going through the motions if lst file isn't open
    }
    syms = SortAsmSyms();
    if( syms != nullptr ) {
        /* first write out the segments */
        LstMsg( "\n\nSegments and Groups:\n\n" );
        LstMsg( "                N a m e                 Size" );
        LstMsg( "     Length   Align   Combine Class\n\n" );
        /* write out groups with associated segments */
        for( i = 0; i < state().AsmSymCount; ++i ) {
            log_group( syms, syms[i] );
        }
        /* write out remaining segments, outside any group */
        for( i = 0; i < state().AsmSymCount; ++i ) {
            log_segment( syms[i], nullptr );
        }
        LstMsg( "\n" );

        /* next write out procedures and stuff */
        LstMsg( "\n\nProcedures:\n\n" );
        LstMsg( "                N a m e                 Type" );
        LstMsg( "     Value    Attr\n\n" );
        for( i = 0; i < state().AsmSymCount; ++i ) {
            log_proc( syms[i] );
        }
        LstMsg( "\n" );

        /* next write out symbols */
        LstMsg( "\n\nSymbols:\n\n" );
        LstMsg( "                N a m e                 Type" );
        LstMsg( "     Value    Attr\n\n" );
        for( i = 0; i < state().AsmSymCount; ++i ) {
            log_symbol( syms[i] );
        }
        LstMsg( "\n" );

        /* free the sorted symbols */
        MemFree( syms );
    }
}

}  // namespace cb_wasm
