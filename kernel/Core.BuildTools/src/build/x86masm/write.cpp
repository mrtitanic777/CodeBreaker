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
* Description:  Write translated object module.
*
****************************************************************************/

#include "build/x86masm/base.h"
#include "build/x86masm/asmglob.h"
#include "build/x86masm/asmeval.h"
#include "build/x86masm/omffixup.h"
#include "build/x86masm/files.h"
#include "build/x86masm/mangle.h"
#include "build/x86masm/directiv.h"
#include "build/x86masm/queues.h"
#include "build/x86masm/asmlabel.h"
#include "build/x86masm/asminput.h"
#include "build/x86masm/asmfixup.h"
#include "build/x86masm/condasm.h"
#include "build/x86masm/omfobjre.h"
#include "build/x86masm/omfgen.h"
#include "build/x86masm/omfgenio.h"
#include "build/x86masm/macro.h"
#include "build/x86masm/run.h"

namespace cb_wasm {

static constexpr std::uint8_t TARGET_NO_DISPL( int target ) { return static_cast<std::uint8_t>( target | 4 ); }   // (without a displacement)

// MASM doesn't mix 16 and 32-bit fixupp into one record, but WASM does
// use following macro to separate 16 and 32-bit fixupp into two fixupp records
// it is for better compatibility with MASM
#define SEPARATE_FIXUPP_16_32

// MASM doesn't put private PROC symbol into object module, but WASM does
// if you want exactly same behaviour as MASM then undefine following macro
#define PRIVATE_PROC_INFO

#define MAX_REC_LENGTH  0xFFFEL

enum {
    TIME_SEC_B  = 0,
    TIME_SEC_F  = 0x001f,
    TIME_MIN_B  = 5,
    TIME_MIN_F  = 0x07e0,
    TIME_HOUR_B = 11,
    TIME_HOUR_F = 0xf800
};

enum {
    DATE_DAY_B  = 0,
    DATE_DAY_F  = 0x001f,
    DATE_MON_B  = 5,
    DATE_MON_F  = 0x01e0,
    DATE_YEAR_B = 9,
    DATE_YEAR_F = 0xfe00
};

extern void             CmdlParamsInit();

namespace {

// What this file keeps for a run.
struct State {
    const FNAME      *FNames = nullptr;
    std::uint32_t    lastLineNumber;
};

State& state() { return Run::part<State>(); }

}  // namespace

const FNAME *AddFlist( char const *name )
/***************************************/
{
    FNAME       *flist;
    FNAME       *last;
    const char  *fname;
    size_t      len1;
    size_t      len2;

    len1 = strlen( name ) + 1;
    const std::string whole = full_name( name );
    fname = whole.c_str();
    len2 = strlen( fname ) + 1;
    last = (FNAME *)state().FNames;
    for( flist = last; flist != nullptr; flist = flist->next ) {
        if( strcmp( name, flist->name ) == 0 )
            return( flist );
        if( strcmp( fname, flist->fullname ) == 0 )
            return( flist );
        last = flist;
    }
    flist = MemAllocSafe( sizeof( FNAME ) );
    flist->name = MemAllocSafe( len1 );
    memcpy( flist->name, name, len1 );
    flist->fullname = MemAllocSafe( len2 );
    memcpy( flist->fullname, fname, len2 );
    flist->mtime = changed_at( whole );
    flist->next = nullptr;
    if( state().FNames == nullptr ) {
        state().FNames = flist;
    } else {
        last->next = flist;
    }
    return( flist );
}

static void FreeFlist()
/***************************/
{
    const FNAME   *curr;

    for( ; (curr = state().FNames) != nullptr; ) {
        state().FNames = curr->next;
        MemFree( curr->fullname );
        MemFree( curr->name );
        MemFree( (void *)curr );
    }
}

static void write_init()
/****************************/
{
    dir_node_handle dir;

    run().BufSize        = 0;
    run().FixupList.head = nullptr;
    run().FixupList.tail = nullptr;
    run().CurrProc       = nullptr;
    run().DefineProc     = false;
    run().Use32          = false;
    run().write_to_file  = true;

    dir = AllocD( "" );
    if( dir != nullptr ) {
        dir_init( dir, TAB_CLASS_LNAME );
        AddLnameData( dir );
    }
    ModuleInit();
    FixInit();      /* OMF output init */
}

static void write_fini()
/****************************/
{
    FixFini();      /* OMF output fini */
    ModuleFini();
    FreeFlist();
}

void OutSelect( bool starts )
/***************************/
{
    obj_rec_handle  objr;
    std::uint32_t   curr;

    if( starts ) {
        if( !run().Options.output_comment_data_in_code_records
          || run().Globals.data_in_code
          || !run().Globals.code_seg )
            return;
        run().Globals.sel_start = GetCurrAddr();
        run().Globals.data_in_code = true;
    } else {
        if( !run().Options.output_comment_data_in_code_records || !run().Globals.data_in_code )
            return;
        run().Globals.sel_idx = run().CurrSeg->seg->e.seginfo->idx;
        run().Globals.data_in_code = false;

        if( (run().Parse_Pass > PASS_1) && !run().PhaseError ) {
            objr = ObjNewRec( CMD_COMENT );
            objr->u.coment.attr = CMT_TNP;
            objr->u.coment.token_class = CMT_DISASM_DIRECTIVE;

            curr = GetCurrAddr();
            if( (run().Globals.sel_start > 0xffffUL) || (curr > 0xffffUL) ) {
                ObjAllocData( objr, 11 );
                ObjPut8( objr, DDIR_SCAN_TABLE_32 );
                ObjPutIndex( objr, run().Globals.sel_idx );
                ObjPut32( objr, run().Globals.sel_start );
                ObjPut32( objr, GetCurrAddr() );
            } else {
                ObjAllocData( objr, 7 );
                ObjPut8( objr, DDIR_SCAN_TABLE );
                ObjPutIndex( objr, run().Globals.sel_idx );
                ObjPut16( objr, (std::uint16_t)run().Globals.sel_start );
                ObjPut16( objr, (std::uint16_t)GetCurrAddr() );
            }
            ObjTruncRec( objr );
            write_record( objr, true );
        }
        run().Globals.sel_idx = 0;
        run().Globals.sel_start = 0;
    }
}

static void write_end_of_pass1()
/************************************/
{
    obj_rec_handle  objr;

    objr = ObjNewRec( CMD_COMENT );
    objr->u.coment.attr = 0x00;
    objr->u.coment.token_class = CMT_MS_END_PASS_1;
    ObjAttachData( objr, (std::uint8_t *)"\x001", 1 );
    write_record( objr, true );
}

static void write_dosseg()
/******************************/
{
    obj_rec_handle  objr;

    objr = ObjNewRec( CMD_COMENT );
    objr->u.coment.attr = CMT_TNP;
    objr->u.coment.token_class = CMT_DOSSEG;
    ObjAttachData( objr, (std::uint8_t *)"", 0 );
    write_record( objr, true );
}

static void write_lib()
/***************************/
{
    obj_rec_handle  objr;
    dir_node_handle curr;
    char            *name;
    size_t          len;

    for( curr = run().Tables[TAB_LIB].head; curr != nullptr; curr = curr->next ) {
        name = curr->sym.name;
        len = strlen( name );
        if( len > 255 )
            len = 255;
        objr = ObjNewRec( CMD_COMENT );
        objr->u.coment.attr = CMT_TNP;
        objr->u.coment.token_class = CMT_DEFAULT_LIBRARY;
        ObjAttachData( objr, (std::uint8_t *)name, (std::uint16_t)len );
        write_record( objr, true );
    }
}

static void write_one_export( dir_node_handle dir )
/*************************************************/
{
    obj_rec_handle  objr;
    char            *name;
    proc_info       *info;
    size_t          len;

    info = dir->e.procinfo;
    if( info->is_export ) {
        objr = ObjNewRec( CMD_COMENT );
        objr->u.coment.attr = 0x00;
        objr->u.coment.token_class = CMT_DLL_ENTRY;

        name = Mangle( &dir->sym );
        len = strlen( name );
        if( len > 255 )
            len = 255;

        ObjAllocData( objr, (std::uint16_t)( 1 + 1 + 1 + len + 1 ) );
        ObjPut8( objr, 2 );
        ObjPut8( objr, 0 );             // temporary
        ObjPutName( objr, name, (std::uint8_t)len );
        ObjPut8( objr, 0 );
        write_record( objr, true );

        MemFree( name );
    }
}

static void write_export()
/******************************/
{
    dir_node_handle dir;

    for( dir = run().Tables[TAB_PROC].head; dir != nullptr; dir = dir->next ) {
        write_one_export( dir );
    }
}

static void write_grp()
/***************************/
{
    dir_node_handle grp;
    dir_node_handle segminfo;
    seg_list        *seg;
    obj_rec_handle  objr;
    std::uint32_t   line_num;
    direct_idx      grp_idx;

    line_num = run().LineNumber;
    grp_idx = 0;
    for( grp = run().Tables[TAB_GRP].head; grp != nullptr; grp = grp->next ) {
        objr = ObjNewRec( CMD_GRPDEF );
        grp_idx++;
        objr->u.grpdef.idx = grp_idx;
        /* we might need up to 3 bytes for each seg in dgroup and 2 byte for
           the group name index */
        ObjAllocData( objr, 2 + 3 * grp->e.grpinfo->numseg );
        ObjPutIndex( objr, grp->e.grpinfo->idx );
        for( seg = grp->e.grpinfo->seglist; seg != nullptr; seg = seg->next ) {
            segminfo = (dir_node_handle)seg->seg;
            if( segminfo->sym.segment == nullptr ) {
                run().LineNumber = grp->line_num;
                AsmErr( SEG_NOT_DEFINED, segminfo->sym.name );
                run().write_to_file = false;
                run().LineNumber = line_num;
            } else {
                ObjPut8( objr, GRP_SEGIDX );
                ObjPutIndex( objr, segminfo->e.seginfo->idx);
            }
        }
        grp->e.grpinfo->idx = grp_idx;
        if( run().write_to_file ) {
            ObjTruncRec( objr );
            write_record( objr, true );
        } else {
            ObjKillRec( objr );
        }
    }
}

static void write_seg()
/***************************/
{
    dir_node_handle dir;
    obj_rec_handle  objr;
    direct_idx      seg_idx;

    seg_idx = 0;
    for( dir = run().Tables[TAB_SEG].head; dir != nullptr; dir = dir->next ) {
        if( dir->sym.segment == nullptr ) {
            AsmErr( SEG_NOT_DEFINED, dir->sym.name );
            continue;
        }
        seg_idx++;
        objr = ObjNewRec( CMD_SEGDEF );
        objr->is_32 = 1;
        objr->u.segdef.ovl_name_idx = 1;
        objr->u.segdef.seg_name_idx = dir->e.seginfo->idx;
        objr->u.segdef.class_name_idx = ((dir_node_handle)dir->e.seginfo->class_name)->e.lnameinfo->idx;
        objr->u.segdef.seg_length = dir->e.seginfo->length;
        objr->u.segdef.align = dir->e.seginfo->align;
        objr->u.segdef.combine = dir->e.seginfo->combine;
        objr->u.segdef.use_32 = dir->e.seginfo->use32;
        objr->u.segdef.access_valid = 0;
        objr->u.segdef.abs.frame = dir->e.seginfo->abs_frame;
        objr->u.segdef.abs.offset = 0;
        objr->u.segdef.idx = seg_idx;
        write_record( objr, false );

        if( dir->e.seginfo->iscode == SEGTYPE_ISCODE ) {
            objr = ObjNewRec( CMD_COMENT );
            objr->u.coment.attr = CMT_TNP;
            objr->u.coment.token_class = CMT_LINKER_DIRECTIVE;
            ObjAllocData( objr, 3  );
            ObjPut8( objr, LDIR_OPT_FAR_CALLS );
            ObjPutIndex( objr, seg_idx );
            ObjTruncRec( objr );
            write_record( objr, true );
        }
        dir->e.seginfo->idx = seg_idx;
    }
}

static void write_lnames()
/******************************/
{
    obj_rec_handle  objr;

    objr = ObjNewRec( CMD_LNAMES );
    objr->u.lnames.first_idx = 1;
    objr->u.lnames.num_names = 0;
    if( GetLnameData( objr ) ) {
        write_record( objr, true );
    } else {
        ObjKillRec( objr );
    }
}

static unsigned char opsize( memtype mem_type )
/*********************************************/
{
    switch( mem_type ) {
    case MT_EMPTY:  return( 0 );
    case MT_SBYTE:
    case MT_BYTE:   return( 1 );
    case MT_SWORD:
    case MT_WORD:   return( 2 );
    case MT_SDWORD:
    case MT_DWORD:  return( 4 );
    case MT_FWORD:  return( 6 );
    case MT_QWORD:  return( 8 );
    case MT_TBYTE:  return( 10 );
    case MT_OWORD:  return( 16 );
    default:        return( 0 );
    }
}

#define THREE_BYTE_MAX ( (1UL << 24) - 1 )

static int get_size_in_commdef( std::uint32_t value )
/***************************************************/
{
    /* The spec allows up to 128 in a one byte size field, but lots
       of software has problems with that, so we'll restrict ourselves
       to 127.
    */
    if( value < 128 ) {
        return( 1 );    /* 1 byte value */
    } else if( value <= USHRT_MAX ) {
        return( 3 );    /* 1 byte flag + 2 byte value */
    } else if( value <= THREE_BYTE_MAX ) {
        return( 4 );    /* 1 byte flag + 3 byte value */
    } else { // if( value <= ULONG_MAX )
        return( 5 );    /* 1 byte flag + 4 byte value */
    }
}

static void write_external()
/********************************/
{
    obj_rec_handle  objr;
    dir_node_handle start;
    dir_node_handle first;
    dir_node_handle curr;
    dir_node_handle last;
    direct_idx      ext_idx;
    size_t          total_size;
    size_t          len;
    char            *name;
    uint            varsize;
    uint            symsize;
    std::uint32_t   value;
    uint            i;

    last = nullptr;
    ext_idx = 0;
    if( run().Tables[TAB_EXT].head == nullptr ) {
        /*
         * no externals list, try FPPATCH externals list
         */
        start = run().Tables[TAB_FPPATCH].head;
    } else {
        /*
         * concatenate externals with FPPATCH externals
         */
        start = run().Tables[TAB_EXT].head;
        run().Tables[TAB_EXT].tail->next = run().Tables[TAB_FPPATCH].head;
    }
    /*
     * process concatenated externals list
     */
    for( ; start != nullptr; start = last ) {
        first = nullptr;
        total_size = 0;
        for( curr = start;
          ( curr != nullptr ) && ( curr->e.extinfo->comm == start->e.extinfo->comm );
          curr = curr->next ) {
            if( !curr->sym.referenced )
                continue;
            if( first == nullptr ) {
                first = curr;
            }
            name = Mangle( &curr->sym );
            len = strlen( name );
            MemFree( name );
            if( len > 255 )
                len = 255;
            /* + 1 for string len + 1 for type index */
            len += 2;
            if( first->e.extinfo->comm ) {
                //  + 1 for data type //
                len += 1;
                varsize = opsize( curr->sym.mem_type );
                if( curr->e.extinfo->comm_distance == T_FAR ) {
                    len += get_size_in_commdef( varsize );
                    len += get_size_in_commdef( curr->e.extinfo->comm_size );
                } else {
                    len += get_size_in_commdef( curr->e.extinfo->comm_size );
                }
            }
            if( total_size + len > MAX_REC_LENGTH )
                break;
            total_size += len;
        }
        last = curr;
        if( total_size == 0 )
            continue;
        objr = ObjNewRec( static_cast<std::uint8_t>( ( first->e.extinfo->comm ) ? CMD_COMDEF : CMD_EXTDEF ) );
        objr->u.extdef.first_idx = 0;
        objr->u.extdef.num_names = 0;
        ObjAllocData( objr, (std::uint16_t)total_size );
        for( curr = first;
          ( curr != last ) && ( curr->e.extinfo->comm == first->e.extinfo->comm );
          curr = curr->next ) {
            if( !curr->sym.referenced )
                continue;
            ext_idx++;
            objr->u.extdef.num_names++;
            curr->e.extinfo->idx = ext_idx;
            name = Mangle( &curr->sym );
            len = strlen( name );
            if( len > 255 )
                len = 255;
            ObjPutName( objr, name, (std::uint8_t)len );
            MemFree( name );
            ObjPut8( objr, 0 );    // for the type index
            if( first->e.extinfo->comm ) {
                /* now add the data type & communal length */
                if( curr->e.extinfo->comm_distance == T_FAR ) {
                    ObjPut8( objr, COMDEF_FAR );
                } else {
                    ObjPut8( objr, COMDEF_NEAR );
                }
                value = curr->e.extinfo->comm_size;
                varsize = get_size_in_commdef( value );
                switch( varsize ) {
                case 1:
                    break;
                case 3:
                    ObjPut8( objr, COMDEF_LEAF_2 );
                    break;
                case 4:
                    ObjPut8( objr, COMDEF_LEAF_3 );
                    break;
                case 5:
                    ObjPut8( objr, COMDEF_LEAF_4 );
                    break;
                }
                if( varsize > 1 )
                    varsize--; /* we already output 1 byte */
                symsize = opsize( curr->sym.mem_type );
                if( curr->e.extinfo->comm_distance != T_FAR ) {
                    value *= symsize;
                }
                for( i = 0; i < varsize; i++ ) {
                    ObjPut8( objr, value % ( UCHAR_MAX + 1 ) );
                    value >>= 8;
                }
                if( curr->e.extinfo->comm_distance == T_FAR ) {
                    /* element size for FAR type */
                    /* mem type always needs <= 1 byte */
                    ObjPut8( objr, (std::uint8_t)symsize );
                }
            }
        }
        if( objr->u.extdef.num_names ) {
            write_record( objr, true );
        } else {
            ObjKillRec( objr );
        }
    }
    if( run().Tables[TAB_EXT].head != nullptr ) {
        /*
         * divide concatenated externals list
         * to original lists
         */
        run().Tables[TAB_EXT].tail->next = nullptr;
    }
}

static void write_header( const char *name )
/******************************************/
{
    obj_rec_handle  objr;
    size_t          len;

    objr = ObjNewRec( CMD_THEADR );
    len = strlen( name );
    if( len > 255 )
        len = 255;
    ObjAllocData( objr, (std::uint16_t)( len + 1 ) );
    ObjPutName( objr, name, (std::uint8_t)len );
    write_record( objr, true );
}

static void get_frame( fixuprec *fixnode, asmfixup *fixup )
/*********************************************************/
{
    if( fixup->frame == nullptr ) {
        if( fixup->fixup_type == FIX_FPPATCH ) {
            fixnode->lr.frame = FRAME_LOC;
            fixnode->lr.frame_datum = 0;
        } else {
            fixnode->lr.frame = FRAME_TARG;
            fixnode->lr.frame_datum = fixnode->lr.target_datum;
        }
    } else if( fixup->frame->state == SYM_GRP ) {
        fixnode->lr.frame = FRAME_GRP;
        fixnode->lr.frame_datum = ((dir_node_handle)fixup->frame)->e.grpinfo->idx;
    } else if( fixup->frame->state == SYM_SEG ) {
        fixnode->lr.frame = FRAME_SEG;
        fixnode->lr.frame_datum = ((dir_node_handle)fixup->frame)->e.seginfo->idx;
    } else if( fixup->frame->state == SYM_EXTERNAL ) {
        fixnode->lr.frame = FRAME_EXT;
        fixnode->lr.frame_datum = ((dir_node_handle)fixup->frame)->e.extinfo->idx;
    } else {
        fixnode->lr.frame = FRAME_TARG;
        fixnode->lr.frame_datum = 0;
    }
}

static fixuprec *CreateFixupRecModend( asmfixup *fixup )
/*******************************************************
 * Create a fixup record for OMF output
 */
{
    fixuprec        *fixnode;       // fixup structure from OMF output
    asm_sym_handle  sym;

    fixnode = FixNew();
    fixnode->next = nullptr;
    fixnode->self_relative = 0;
    fixnode->lr.is_secondary = 0;
    fixnode->lr.target_offset = fixup->u_offset;
    fixnode->loader_resolved = 0;
    fixnode->loc_offset = 0;

    /*------------------------------------*/
    /* Determine the Target and the Frame */
    /*------------------------------------*/

    sym = fixup->sym;
    switch( sym->state ) {
    case SYM_UNDEFINED:
        AsmErr( SYMBOL_NOT_DEFINED, sym->name );
        return( nullptr );
    case SYM_GRP:
    case SYM_SEG:
        AsmError( INVALID_START_ADDRESS );
        return( nullptr );
    case SYM_EXTERNAL:
        if( sym->mem_type == MT_NEAR || sym->mem_type == MT_FAR || sym->mem_type == MT_SHORT ) {
            fixnode->lr.target = TARGET_EXT;
            fixnode->lr.target_datum = ((dir_node_handle)sym)->e.extinfo->idx;
            get_frame( fixnode, fixup );
            return( fixnode );
        } else {
            AsmError( MUST_BE_ASSOCIATED_WITH_CODE );
            return( nullptr );
        }
    default:
        fixnode->lr.target = TARGET_SEG;
        fixnode->lr.target_datum = ((dir_node_handle)sym->segment)->e.seginfo->idx;
        fixnode->lr.frame = FRAME_TARG;
        fixnode->lr.frame_datum = 0;
        return( fixnode );
    }
}

static bool write_modend()
/******************************/
{
    obj_rec_handle  objr;
    fixuprec        *fix;

    objr = ObjNewRec( CMD_MODEND );
    if( run().ModendFixup == nullptr ) {
        objr->u.modend.start_addrs = 0;
        objr->u.modend.is_logical = 0;
        objr->u.modend.main_module = 0;
    } else {
        objr->u.modend.start_addrs = 1;
        objr->u.modend.is_logical = 1;
        objr->u.modend.main_module = 1;
        fix = CreateFixupRecModend( run().ModendFixup );
        if( fix != nullptr ) {
            objr->u.modend.ref.log = fix->lr;
        }
    }
    write_record( objr, true );
    return( RC_OK );
}

static unsigned_32 timet2dosu( time_t stamp )
/*******************************************/
{
    struct tm       *t;
    unsigned short  dos_time;
    unsigned short  dos_date;

    t = gmtime( &stamp );

    dos_date = (unsigned short)( ( t->tm_year - 80 ) << DATE_YEAR_B )
             | (unsigned short)( ( t->tm_mon + 1 ) << DATE_MON_B )
             | (unsigned short)( t->tm_mday << DATE_DAY_B );
    dos_time = (unsigned short)( ( t->tm_hour ) << TIME_HOUR_B )
             | (unsigned short)( t->tm_min << TIME_MIN_B )
             | (unsigned short)( ( t->tm_sec / 2 ) << TIME_SEC_B );
    return( dos_date * 0x10000UL + dos_time );
}

static bool write_autodep()
/*******************************/
{
    obj_rec_handle  objr;
    struct {
        unsigned_32 time;
        char        name[256];
    } data;
    size_t          len;
    const FNAME     *curr;

    if( !run().Options.emit_dependencies )
        return( RC_OK );

    for( curr = state().FNames; curr != nullptr; curr = curr->next ) {
        len = strlen(curr->fullname);
        if( len > 255 )
            len = 255;
        objr = ObjNewRec( CMD_COMENT );
        objr->u.coment.attr = 0x80;
        objr->u.coment.token_class = CMT_DEPENDENCY;
        put32le( (std::uint8_t *)&data.time, timet2dosu( curr->mtime ) );
        data.name[0] = (unsigned char)len;
        memcpy( data.name + 1, curr->fullname, len );
        ObjAttachData( objr, (std::uint8_t *)&data, (std::uint16_t)( sizeof( data.time ) + 1 + len ) );
        write_record( objr, true );
    }
    // one NULL dependency record must be on the end
    objr = ObjNewRec( CMD_COMENT );
    objr->u.coment.attr = CMT_TNP;
    objr->u.coment.token_class = CMT_DEPENDENCY;
    ObjAttachData( objr, (std::uint8_t *)"", 0 );
    write_record( objr, true );
    return( RC_OK );
}

void AddLinnumDataRef()
/***************************/
/* store a reference for the current line at the current address */
{
    line_num_info   *curr;
    std::uint32_t   line_num;

    if( run().in_prologue ) {
        line_num = run().CurrProc->line_num;
    } else {
        line_num = run().LineNumber;
    }
    if( line_num < 0x8000 ) {
        if( state().lastLineNumber != line_num ) {
            curr = MemAllocSafe( sizeof( line_num_info ) );
            curr->number = (std::uint16_t)line_num;
            curr->offset = AsmCodeAddress;
            curr->srcfile = get_curr_srcfile();

            AddLinnumData( curr );
            state().lastLineNumber = line_num;
        }
    }
}

static void write_linnum()
/******************************/
{
    linnum_data     *ldata;
    int             count;
    obj_rec_handle  objr;
    bool            need_32;

    while( (count = GetLinnumData( 0x1000, &ldata, &need_32 )) != 0 ) {
        if( ldata == nullptr ) {
            AsmError( NO_MEMORY );
        } else {
            objr = ObjNewRec( CMD_LINNUM );
            objr->is_32 = need_32;
            objr->u.linnum.num_lines = (std::uint16_t)count;
            objr->u.linnum.lines = ldata;
            objr->u.linnum.base.seg_idx = run().CurrSeg->seg->e.seginfo->idx;
            if( run().CurrSeg->seg->e.seginfo->group == nullptr ) {
                objr->u.linnum.base.grp_idx = 0;
            } else {
                objr->u.linnum.base.grp_idx = ((dir_node_handle)run().CurrSeg->seg->e.seginfo->group)->e.grpinfo->idx;
            }
            objr->u.linnum.base.frame = 0; // fixme ?

            write_record( objr, true );
        }
    }
}

static fixuprec *CreateFixupRec( std::uint32_t offset, asmfixup *fixup )
/***********************************************************************
 * Create a fixup record for OMF output
 */
{
    fixuprec        *fixnode;       // fixup structure from OMF output
    asm_sym_handle  sym;

    fixnode = FixNew();
    fixnode->next = nullptr;
    fixnode->self_relative = 0;
    fixnode->lr.target_offset = 0;
    fixnode->lr.is_secondary = 1;
    fixnode->loader_resolved = 0;
    fixnode->loc_offset = fixup->fixup_loc - offset;

    switch( fixup->fixup_type ) {
    case FIX_RELOFF8:
        fixnode->self_relative = 1;
        /* fall through */
    case FIX_LOBYTE:
        fixnode->loc_method = FIX_LO_BYTE;
        break;
    case FIX_RELOFF16:
        fixnode->self_relative = 1;
        /* fall through */
    case FIX_FPPATCH:
    case FIX_OFF16:
        fixnode->loc_method = FIX_OFFSET;
        break;
    case FIX_RELOFF32:
        fixnode->self_relative = 1;
        /* fall through */
    case FIX_OFF32:
        fixnode->loc_method = FIX_OFFSET386;
        break;
    case FIX_SEG:
        fixnode->loc_method = FIX_BASE;
        break;
    case FIX_PTR16:
        fixnode->loc_method = FIX_POINTER;
        break;
    case FIX_PTR32:
        fixnode->loc_method = FIX_POINTER386;
        break;
    }

    /*------------------------------------*/
    /* Determine the Target and the Frame */
    /*------------------------------------*/

    sym = fixup->sym;
    switch( sym->state ) {
    case SYM_UNDEFINED:
        AsmErr( SYMBOL_NOT_DEFINED, sym->name );
        return( nullptr );
    case SYM_GRP:
        fixnode->lr.target = TARGET_NO_DISPL( TARGET_GRP );
        fixnode->lr.target_datum = ((dir_node_handle)sym)->e.grpinfo->idx;
        if( fixup->frame == nullptr ) {
            fixnode->lr.frame = FRAME_GRP;
            fixnode->lr.frame_datum = fixnode->lr.target_datum;
        } else {
            get_frame( fixnode, fixup );
        }
        break;
    case SYM_SEG:
        fixnode->lr.target = TARGET_NO_DISPL( TARGET_SEG );
        fixnode->lr.target_datum = ((dir_node_handle)sym)->e.seginfo->idx;
        if( fixup->frame == nullptr ) {
            fixnode->lr.frame = FRAME_SEG;
            fixnode->lr.frame_datum = fixnode->lr.target_datum;
        } else {
            get_frame( fixnode, fixup );
        }
        break;
    case SYM_EXTERNAL:
        fixnode->lr.target = TARGET_NO_DISPL( TARGET_EXT );
        fixnode->lr.target_datum = ((dir_node_handle)sym)->e.extinfo->idx;
        get_frame( fixnode, fixup );
        break;
    default:
        fixnode->lr.target = TARGET_NO_DISPL( TARGET_SEG );
        fixnode->lr.target_datum = ((dir_node_handle)sym->segment)->e.seginfo->idx;
        get_frame( fixnode, fixup );
        break;
    }

    /*--------------------*/
    /* Optimize the fixup */
    /*--------------------*/

    if( fixnode->lr.frame == ( fixnode->lr.target - TARGET_NO_DISPL( TARGET_SEG ) ) ) {
        fixnode->lr.frame = FRAME_TARG;
    }
    return( fixnode );
}

#ifdef SEPARATE_FIXUPP_16_32

static void get_fixup_list( std::uint32_t start, fixuprec **fl16, fixuprec **fl32 )
/**********************************************************************************
 * divide fixup record list to the 16-bit or 32-bit list of a fixup record
 */
{
    asmfixup    *fixi;
    fixuprec    *fix;
    fixuprec    *fix16;
    fixuprec    *fix32;

    fix16 = nullptr;
    fix32 = nullptr;
    for( fixi = run().FixupList.head; fixi != nullptr; fixi = fixi->next_loc ) {
        fix = CreateFixupRec( start, fixi );
        if( fix != nullptr ) {
            switch( fix->loc_method ) {
            case FIX_OFFSET386:
            case FIX_POINTER386:
                if( fix32 == nullptr ) {
                    *fl32 = fix;
                } else {
                    fix32->next = fix;
                }
                fix32 = fix;
                break;
            default:
                if( fix16 == nullptr ) {
                    *fl16 = fix;
                } else {
                    fix16->next = fix;
                }
                fix16 = fix;
                break;
            }
        }
    }
    if( fix32 != nullptr ) {
        fix32->next = nullptr;
    }
    if( fix16 != nullptr ) {
        fix16->next = nullptr;
    }
}

#else

int get_fixup_list( std::uint32_t start, fixuprec **fl )
{
    asmfixup    *fixi;
    fixuprec    *fix;
    fixuprec    *fixo;

    fixo = nullptr;
    for( fixi = run().FixupList.head; fixi != nullptr; fixi = fixi->next_loc ) {
        fix = CreateFixupRec( start, fixi );
        if( fix != nullptr ) {
            if( fixo == nullptr ) {
                *fl = fix;
            } else {
                fixo->next = fix;
            }
            fixo = fix;
        }
    }
    if( fixo != nullptr ) {
        fixo->next = nullptr;
    }
}

static void check_need_32bit( obj_rec_handle objr )
/**************************************************
 * figure out if we need the 16-bit or 32-bit form of a fixup record
 */
{
    fixuprec        *fix;

    fix = objr->u.fixupp.fixup;
    for( ;; ) {
        if( fix == nullptr )
            break;
        switch( fix->loc_method ) {
        case FIX_OFFSET386:
        case FIX_POINTER386:
            objr->is_32 = 1;
            break;
        }
        if( (unsigned_32)fix->lr.target_offset > 0xffffUL ) {
            objr->is_32 = 1;
        }
        if( objr->is_32 )
            break;
        fix = fix->next;
    }
}

#endif

static void write_ledata()
/******************************/
{
    obj_rec_handle  objr;
#ifdef SEPARATE_FIXUPP_16_32
    fixuprec        *fl16 = nullptr;
    fixuprec        *fl32 = nullptr;
#else
    fixuprec        *fl = nullptr;
#endif

    if( run().BufSize > 0 ) {
        objr = ObjNewRec( CMD_LEDATA );
        ObjAttachData( objr, run().AsmCodeBuffer, (std::uint16_t)run().BufSize );
        objr->u.ledata.idx = run().CurrSeg->seg->e.seginfo->idx;
        objr->u.ledata.offset = run().CurrSeg->seg->e.seginfo->start_loc;
        if( objr->u.ledata.offset > 0xffffUL )
            objr->is_32 = 1;
        write_record( objr, true );

        /* Process Fixup, if any */
        if( run().FixupList.head != nullptr ) {
#ifdef SEPARATE_FIXUPP_16_32
            get_fixup_list( run().CurrSeg->seg->e.seginfo->start_loc, &fl16, &fl32 );
            /* Process Fixup, if any */
            if( fl16 != nullptr ) {
                objr = ObjNewRec( CMD_FIXUPP );
                objr->is_32 = 0;
                objr->u.fixupp.fixup = fl16;
                write_record( objr, true );
            }
            if( fl32 != nullptr ) {
                objr = ObjNewRec( CMD_FIXUPP );
                objr->is_32 = 1;
                objr->u.fixupp.fixup = fl32;
                write_record( objr, true );
            }
#else
            get_fixup_list( run().CurrSeg->seg->e.seginfo->start_loc, &fl );
            objr = ObjNewRec( CMD_FIXUPP );
            objr->u.fixupp.fixup = run().FixupList.head;
            check_need_32bit( objr );
            write_record( objr, true );
#endif
            run().FixupList.head = nullptr;
            run().FixupList.tail = nullptr;
        }
        /* add line numbers if debugging info is desired */
        if( run().Options.debug_info ) {
            write_linnum();
        }
        run().CurrSeg->seg->e.seginfo->start_loc = run().CurrSeg->seg->e.seginfo->current_loc;
    }
}

static void put_private_proc_in_public_table()
/**************************************************/
{
    dir_node_handle proc;

    /* put private PROC into the pub table */
    for( proc = run().Tables[TAB_PROC].head; proc != nullptr; proc = proc->next ) {
        if( !proc->sym.is_public ) {
            AddPublicProc( proc );
        }
    }
}

static void write_alias()
/*****************************/
{
    obj_rec_handle  objr;
    char            *alias;
    bool            first;

    first = true;
    while( (alias = GetAliasData( first )) != nullptr ) {
        /* output an alias record for this alias */
        objr = ObjNewRec( CMD_ALIAS );
        ObjAttachData( objr, (std::uint8_t *)alias, (std::uint16_t)strlen( alias ) );
        write_record( objr, true );
        first = false;
    }
}

static bool write_pub()
/***************************/
/* note that procedures with public or export visibility are written out here */
{
    GetPublicData();
    return( RC_OK );
}

void FlushCurrSeg()
/***********************/
{
    unsigned i = 0;

    /* this IF is for code segments which contain entirely data up to the
     * point when they are flushed
     * outselect calls flushcurrseg right back
     */
    if( run().CurrSeg == nullptr )
        return;

    /* first check if the last fixup overlaps the end of the ledata record
     * if so, wait until we get more bytes output so that it will not
     */

    if( run().FixupList.tail != nullptr ) {
        switch( run().FixupList.tail->fixup_type ) {
        case FIX_LOBYTE:
        case FIX_RELOFF8:
            i = 1;
            break;
        case FIX_FPPATCH:
        case FIX_OFF16:
        case FIX_RELOFF16:
        case FIX_SEG:
            i = 2;
            break;
        case FIX_PTR16:
        case FIX_OFF32:
        case FIX_RELOFF32:
            i = 4;
            break;
        case FIX_PTR32:
            i = 6;
            break;
        }
        if( run().FixupList.tail->fixup_loc + i - run().CurrSeg->seg->e.seginfo->start_loc > run().BufSize ) {
            return; // can't output the ledata record as is
        }
    }

    write_ledata();
    run().BufSize = 0;
    OutSelect( false );
}

static void reset_seg_len()
/********************************
 * Reset length of all segments to zero
 */
{
    dir_node_handle curr;

    for( curr = run().Tables[TAB_SEG].head; curr != nullptr; curr = curr->next ) {
        if( ( curr->sym.state != SYM_SEG ) || ( curr->sym.segment == nullptr ) )
            continue;
        if( curr->e.seginfo->combine != COMB_STACK ) {
            curr->e.seginfo->length = 0;
        }
        curr->e.seginfo->start_loc = 0; // fixme ?
        curr->e.seginfo->current_loc = 0;
    }
}

static void writepass1stuff( const char *name )
/**************************************************/
{
    if( run().CurrProc != nullptr ) {
        AsmError( END_OF_PROCEDURE_NOT_FOUND );
        return;
    }
    write_header( name );
    write_autodep();
    if( run().Globals.dosseg )
        write_dosseg();
    write_lib();
    write_lnames();
    write_seg();
    write_grp();
    write_external();
    write_alias();
    if( write_pub() )
        return;
    write_export();
    write_end_of_pass1();
}

static void OnePassInit()
/*****************************/
{
    RadixSet( 10 );
    CmdlParamsInit();
    AssumeInit();

    run().EndDirectiveFound = false;
    run().EndDirectiveProc = false;
    run().PhaseError = false;
    run().Modend = false;
    run().PassTotal = 0;
    run().LineNumber = 0;
    state().lastLineNumber = 0;
    run().MacroIntState = MACSTATE_NONE;
}

static std::uint32_t OnePass( char *string )
/******************************************/
{
    OnePassInit();

    IfCondInit();
    ProcStackInit();

    while( ScanLine( string, MAX_LINE_LEN ) ) {
        AsmLine( string );
        if( run().EndDirectiveFound ) {
            break;
        }
    }
    ProcStackFini();
    IfCondFini();
    return( run().PassTotal );
}

void WriteObjModule()
/*************************/
{
    std::uint8_t              codebuf[ MAX_LEDATA_LEN ];
    char                string[ MAX_LINE_LEN ];
    char                *p;
    std::uint32_t       prev_total;
    std::uint32_t       curr_total;
    const char          *name;

    run().AsmCodeBuffer = codebuf;

    AsmSymInit();
    write_init();

    run().Parse_Pass = PASS_1;
    prev_total = OnePass( string );
    if( run().EndDirectiveFound ) {
        if( !run().Options.stop_at_end ) {
            while( ScanLine( string, MAX_LINE_LEN ) ) {
                p = string;
                while( isspace( *p ) )
                    ++p;
                if( *p != '\0' ) {
                    AsmWarn( 1, END_DIRECTIVE_REQUIRED );
                    break;
                }
            }
        }
    } else {
        AsmError( END_DIRECTIVE_REQUIRED );
    }
    while( PopLineQueue() ) {
    }
#ifdef PRIVATE_PROC_INFO
    put_private_proc_in_public_table();
#else
    if( run().Options.debug_info ) {
        put_private_proc_in_public_table();
    }
#endif
    if( run().Options.debug_info || run().Options.module_name == nullptr ) {
        name = run().ModuleInfo.srcfile->fullname;
    } else {
        name = run().Options.module_name;
    }
    for( ;; ) {
        if( !run().write_to_file || run().Options.error_count > 0 )
            break;
        writepass1stuff( name );
        ++run().Parse_Pass;
        /* restore macros PURGEd on the previous pass: include guards (e.g.
         * VMM.INC's `ifndef _VMM_`) stop their definitions being re-read, so
         * without this a purged macro stays gone on every later pass */
        AsmRestorePurgedMacros();
        /* drop user EQU/= constants so the source re-scan re-establishes them in
         * order (MASM rebuilds symbols each pass); fixes order-dependent IFDEFs
         * like Create_..._Service_Table diverging between passes */
        AsmResetPassConstants();
        run().source->to_beginning();
        reset_seg_len();
        run().BufSize = 0;
        run().MacroLocalVarCounter = 0;
        run().Globals.data_in_code = false;
        PrepAnonLabels();

        curr_total = OnePass( string );
        // remove all remaining lines and deallocate corresponding memory
        while( ScanLine( string, MAX_LINE_LEN ) ) {
        }
        while( PopLineQueue() ) {
        }
        if( !run().PhaseError && prev_total == curr_total )
            break;
        ObjWriteClose( true );
        ObjWriteOpen();
        prev_total = curr_total;
    }
    if( run().write_to_file && run().Options.error_count == 0 )
        write_modend();
    if( !run().Options.quiet )
        PrintStats();

    /* Write a symbol listing file (if requested) */
    WriteListing();

    write_fini();
    AsmSymFini();
}

}  // namespace cb_wasm
