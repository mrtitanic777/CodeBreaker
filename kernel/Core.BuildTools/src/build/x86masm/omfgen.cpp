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
* Description:  Microsoft style OMF output routines.
*
****************************************************************************/

#include "build/x86masm/base.h"
#include "build/x86masm/asmglob.h"
#include "build/x86masm/omfgenio.h"
#include "build/x86masm/directiv.h"
#include "build/x86masm/omfobjre.h"
#include "build/x86masm/omfgen.h"
#include "build/x86masm/queues.h"
#include "build/x86masm/omflifix.h"
#include "build/x86masm/omffixup.h"
#include "build/x86masm/run.h"

namespace cb_wasm {

namespace {

// What this file keeps for a run.
struct State {
    lifix_list   lifList;
};

State& state() { return Run::part<State>(); }

}  // namespace

static int writeMisc( obj_rec_handle objr )
/*
    For 16-bit records which are the same under Intel, PharLap, and MS OMFs
*/
{
    std::uint8_t  *ptr;
    std::uint16_t len;
    std::uint16_t save;

    save = ObjRTell( objr );
    ObjRSeek( objr, 0 );
    len = ObjRemain( objr );
    ptr = ObjGet( objr, len );
    ObjWriteRec( objr->command, len, ptr );
    ObjRSeek( objr, save );
    return( 0 );
}

static int writeMisc32( obj_rec_handle objr )
/*
    For 32-bit records which are the same under Intel, PharLap, and MS OMFs
*/
{
    std::uint8_t  *ptr;
    std::uint16_t len;
    std::uint8_t  cmd;
    std::uint16_t save;

    save = ObjRTell( objr );
    ObjRSeek( objr, 0 );
    len = ObjRemain( objr );
    ptr = ObjGet( objr, len );
    cmd = objr->command;
    if( objr->is_32 ) {
        cmd |= 0x01;
    }
    ObjWriteRec( cmd, len, ptr );
    ObjRSeek( objr, save );
    return( 0 );
}

static int writeComent( obj_rec_handle objr )
{
    std::uint8_t  *ptr;
    std::uint16_t len;
    std::uint16_t save;

    ObjWBegRec( CMD_COMENT );
    ObjWrite8( objr->u.coment.attr );
    ObjWrite8( objr->u.coment.token_class );
    save = ObjRTell( objr );
    len = ObjRemain( objr );
    ptr = ObjGet( objr, len );
    ObjWrite( ptr, len );
    ObjRSeek( objr, save );
    ObjWEndRec();
    return( 0 );
}

static int writeSegdef( obj_rec_handle objr )
{
    int         is32;
    std::uint8_t      acbp;
    std::uint8_t      align;

    is32 = objr->u.segdef.use_32 != 0;
    ObjWBegRec( static_cast<std::uint8_t>( is32 ? CMD_SEGD32 : CMD_SEGDEF ) );
    acbp = objr->u.segdef.combine << 2;
    if( is32 ) {
        acbp |= 1;
    }
    align = objr->u.segdef.align;
    switch( align ) {
    case SEGDEF_ALIGN_ABS:      acbp |= ALIGN_ABS << 5;     break;
    case SEGDEF_ALIGN_BYTE:     acbp |= ALIGN_BYTE << 5;    break;
    case SEGDEF_ALIGN_WORD:     acbp |= ALIGN_WORD << 5;    break;
    case SEGDEF_ALIGN_PARA:     acbp |= ALIGN_PARA << 5;    break;
    case SEGDEF_ALIGN_PAGE:     acbp |= ALIGN_PAGE << 5;    break;
    case SEGDEF_ALIGN_DWORD:    acbp |= ALIGN_DWORD << 5;   break;
    case SEGDEF_ALIGN_4KPAGE:
        acbp |= ALIGN_PAGE;
        break;
    default:
        break;
    }
    if( !is32 && objr->u.segdef.seg_length == 0x10000 ) {
        acbp |= 0x02;   /* BIG bit */ /* FIXME no support for 2**32 */
    }
    ObjWrite8( acbp );
    if( align == SEGDEF_ALIGN_ABS ) {
        // absolut segment has frame=word and offset=byte
        // it isn't fixupp physical reference
        // and don't depend on segment size (16/32bit)
        ObjWrite16( objr->u.segdef.abs.frame );
        ObjWrite8( (std::uint8_t)objr->u.segdef.abs.offset );
    }
    if( is32 ) {
        ObjWrite32( objr->u.segdef.seg_length );
    } else {
        ObjWrite16( (std::uint16_t)objr->u.segdef.seg_length );
    }
    ObjWriteIndex( objr->u.segdef.seg_name_idx );
    ObjWriteIndex( objr->u.segdef.class_name_idx );
    ObjWriteIndex( objr->u.segdef.ovl_name_idx );
    ObjWEndRec();
    return( 0 );
}

static int writeFixup( obj_rec_handle objr )
{
    int         is32;
    fixuprec    *walk;
    std::uint8_t      buf[ FIX_GEN_MAX ];
    std::uint16_t     len;
    std::uint16_t     len_written;
    std::uint8_t      cmd1;
    std::uint8_t      cmd2;

    walk = objr->u.fixupp.fixup;
    if( walk == nullptr ) {
            /* huh? this shouldn't really happen... */
        return( 0 );
    }
    is32 = objr->is_32;
    cmd1 = static_cast<std::uint8_t>( is32 ? CMD_FIXU32 : CMD_FIXUPP );
    cmd2 = static_cast<std::uint8_t>( is32 ? FIX_GEN_MS386 : FIX_GEN_INTEL );
    /* we don't want to write FIXUP records that are too large, so we limit
       our records to approximately 1024 bytes */
    do {
        len_written = 0;
        ObjWBegRec( cmd1 );
        while( walk != nullptr && len_written < 1024 - FIX_GEN_MAX ) {
            walk->loc_offset += LifixDelta( &state().lifList, (std::uint16_t)walk->loc_offset );
            len = FixGenFix( walk, buf, cmd2 );
            ObjWrite( buf, len );
            walk = walk->next;
            len_written += len;
        }
        ObjWEndRec();
    } while( walk != nullptr );
    return( 0 );
}

static int writeLedata( obj_rec_handle objr )
{
    std::uint16_t     save;
    std::uint8_t      *ptr;
    std::uint16_t     len;
    int         is32;

    LifixDestroy( &state().lifList );
    LifixInit( &state().lifList );
    is32 = objr->is_32;
    ObjWBegRec( static_cast<std::uint8_t>( is32 ? CMD_LEDA32 : CMD_LEDATA ) );
    ObjWriteIndex( objr->u.ledata.idx );
    if( is32 ) {
        ObjWrite32( objr->u.ledata.offset );
    } else {
        ObjWrite16( (std::uint16_t)objr->u.ledata.offset );
    }
    save = ObjRTell( objr );
    len = ObjRemain( objr );
    ptr = ObjGet( objr, len );
    ObjWrite( ptr, len );
    ObjWEndRec();
    ObjRSeek( objr, save );
    return( 0 );
}

static int writeLidata( obj_rec_handle objr )
{
    std::uint16_t     save;
    std::uint8_t      *ptr;
    std::uint16_t     len;
    int         is32;

    LifixDestroy( &state().lifList );
    LifixInit( &state().lifList );
    save = ObjRTell( objr );
    is32 = objr->is_32;
    ObjWBegRec( static_cast<std::uint8_t>( is32 ? CMD_LIDA32 : CMD_LIDATA ) );
    ObjWriteIndex( objr->u.lidata.idx );
    if( is32 ) {
        ObjWrite32( objr->u.lidata.offset );
    } else {
        ObjWrite16( (std::uint16_t)objr->u.lidata.offset );
    }
    /* ok, already in our format */
    len = ObjRemain( objr );
    ptr = ObjGet( objr, len );
    ObjWrite( ptr, len );
    ObjWEndRec();
    ObjRSeek( objr, save );
    return( 0 );
}

static int writeTheadr( obj_rec_handle objr )
{
        /* here's our initialization code */
    LifixInit( &state().lifList );

    return( writeMisc( objr ) );
}

static int writeModend( obj_rec_handle objr )
{
    std::uint16_t len;
    int     is32;
    std::uint8_t  buf[ 1 + FIX_GEN_MAX ];
    int     is_log;

    is32 = objr->is_32;
    len = 1;
    buf[0] = objr->u.modend.main_module != 0 ? 0x80 : 0;
    if( objr->u.modend.start_addrs ) {
        buf[0] |= 0x40;
        is_log = objr->u.modend.is_logical != 0;
        if( is_log ) {
            buf[0] |= 1;
        }
        len += FixGenRef( &objr->u.modend.ref, is_log, buf + 1, is32 ? FIX_GEN_MS386 : FIX_GEN_INTEL );
    }
    if( buf[0] == 0 ) {
        is32 = 0;       /* no need for MODE32 in this case */
    }
    ObjWriteRec( static_cast<std::uint8_t>( is32 ? CMD_MODE32 : CMD_MODEND ), len, buf );
    /* here's our fini code */
    LifixDestroy( &state().lifList );

    return( 0 );
}

static void writeBase( obj_rec_handle objr )
{
    std::uint16_t grp_idx;
    std::uint16_t seg_idx;

    grp_idx = objr->u.base.grp_idx;
    seg_idx = objr->u.base.seg_idx;
    ObjWriteIndex( grp_idx );
    ObjWriteIndex( seg_idx );
    if( grp_idx == 0 && seg_idx == 0 ) {
        ObjWrite16( objr->u.base.frame );
    }
}

static int writeComdat( obj_rec_handle objr )
{
    std::uint8_t      *ptr;
    std::uint16_t     len;
    std::uint16_t     save;
    int         is32;

    save = ObjRTell( objr );
    is32 = objr->is_32;
    if( is32 ) {
        objr->command |= 1;
    }
    ObjWBegRec( objr->command );
    ObjWrite8( objr->u.comdat.flags );
    ObjWrite8( objr->u.comdat.attributes );
    ObjWrite8( objr->u.comdat.align );
    if( is32 ) {
        ObjWrite32( objr->u.comdat.offset );
    } else {
        ObjWrite16( (std::uint16_t)objr->u.comdat.offset );
    }
    ObjWriteIndex( objr->u.comdat.type_idx );
    if( ( objr->u.comdat.attributes & COMDAT_ALLOC_MASK ) == COMDAT_EXPLICIT ) {
        writeBase( objr );
    }
    ObjWriteIndex( objr->u.comdat.public_name_idx );
    /* record is already in ms omf format */
    len = ObjRemain( objr );
    ptr = ObjGet( objr, len );
    ObjWrite( ptr, len );
    ObjWEndRec();
    ObjRSeek( objr, save );
    return( 0 );
}

static int writePubdef( obj_rec_handle objr )
{
    int         is32;
    const char  *name;
    size_t       name_len;
    pubdef_data *pubdata;
    pubdef_data *pubstop;

    is32 = objr->is_32;
    if( is32 ) {
        objr->command |= 1;
    }
    ObjWBegRec( objr->command );
    writeBase( objr );
    pubdata = objr->u.pubdef.pubs;
    if( pubdata != nullptr ) {
        pubstop = pubdata + objr->u.pubdef.num_pubs;
        while( pubdata < pubstop ) {
            name = NameGet( pubdata->name );
            name_len = strlen( name );
            if( name_len > 255 )
                name_len = 255;
            ObjWrite8( (std::uint8_t)name_len );
            ObjWrite( (std::uint8_t *)name, (std::uint16_t)name_len );
            if( is32 ) {
                ObjWrite32( pubdata->offset );
            } else {
                ObjWrite16( (std::uint16_t)pubdata->offset );
            }
            ObjWriteIndex( pubdata->type.idx );
            ++pubdata;
        }
    }
    ObjWEndRec();
    return( 0 );
}

static void writeLinnumData( obj_rec_handle objr )
{
    int  is32;
    linnum_data *cur;
    linnum_data *stop;

    is32 = objr->is_32;
    cur = objr->u.linnum.lines;
    stop = cur + objr->u.linnum.num_lines;
    while( cur < stop ) {
        ObjWrite16( cur->number );
        if( is32 ) {
            ObjWrite32( cur->offset );
        } else {
            ObjWrite16( (std::uint16_t)cur->offset );
        }
        ++cur;
    }
}

static int writeLinnum( obj_rec_handle objr )
{
    int         is32;

    is32 = objr->is_32;
    ObjWBegRec( static_cast<std::uint8_t>( is32 ? CMD_LINN32 : CMD_LINNUM ) );
    writeBase( objr );
    writeLinnumData(objr );
    ObjWEndRec();
    return( 0 );
}

static int writeLinsym( obj_rec_handle objr )
{
    int         is32;

    is32 = objr->is_32;
    ObjWBegRec( static_cast<std::uint8_t>( is32 ? CMD_LINS32 : CMD_LINSYM ) );
    ObjWrite8( objr->u.linsym.flags );
    ObjWriteIndex( objr->u.linsym.public_name_idx );
    writeLinnumData( objr );
    ObjWEndRec();
    return( 0 );
}

void write_record( obj_rec_handle objr, bool kill )
/*************************************************/
{
    ObjRSeek( objr, 0 );
    switch( objr->command ) {
    case CMD_THEADR:
        writeTheadr( objr );
        break;
    case CMD_COMENT:
        writeComent( objr );
        break;
    case CMD_MODEND:
        writeModend( objr );
        break;
    case CMD_SEGDEF:
        writeSegdef( objr );
        break;
    case CMD_LEDATA:
        writeLedata( objr );
        break;
    case CMD_FIXUPP:
        writeFixup( objr );
        break;
    case CMD_PUBDEF:
        writePubdef( objr );
        break;
    case CMD_LINNUM:
        writeLinnum( objr );
        break;
    case CMD_LIDATA:
        writeLidata( objr );
        break;
    case CMD_STATIC_PUBDEF:
        writePubdef( objr );
        break;
    case CMD_COMDAT:
        writeComdat( objr );
        break;
    case CMD_LINSYM:
        writeLinsym( objr );
        break;
    case CMD_STATIC_EXTDEF:
    case CMD_BAKPAT:
    case CMD_NBKPAT:
        writeMisc32( objr );
        break;
    case CMD_EXTDEF:
    case CMD_LNAMES:
    case CMD_GRPDEF:
    case CMD_TYPDEF:
    case CMD_COMDEF:
    case CMD_CEXTDEF:
    case CMD_STATIC_COMDEF:
    case CMD_ALIAS:
    case CMD_LLNAMES:
        writeMisc( objr );
        break;
    }
    if( kill ) {
        ObjKillRec( objr );
    }
}

}  // namespace cb_wasm
