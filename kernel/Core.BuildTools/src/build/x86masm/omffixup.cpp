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
#include "build/x86masm/omffixup.h"
#include "build/x86masm/omfgenio.h"
#include "build/x86masm/run.h"

namespace cb_wasm {

namespace {

// What this file keeps for a run.
struct State {
    carve_t  myCarver;
};

State& state() { return Run::part<State>(); }

}  // namespace

void FixInit()
/******************/
{
    state().myCarver = CarveCreate( sizeof( fixuprec ), 64 );
}

void FixFini()
/******************/
{
    CarveDestroy( state().myCarver );
}

fixuprec *FixNew()
/**********************/
{
    return( CarveAlloc( state().myCarver ) );
}

fixuprec *FixDup( const fixuprec *fix )
/*************************************/
{
    fixuprec    *added;

    if( fix == nullptr ) {
        return( nullptr );
    }
    added = CarveAlloc( state().myCarver );
    *added = *fix;
    return( added );
}

void FixKill( fixuprec *fix )
/***************************/
{
    CarveFree( state().myCarver, fix );
}

static std::uint8_t *putIndex( std::uint8_t *p, std::uint16_t index )
{
    if( index > 0x7f ) {
        *p++ = 0x80 | ( index >> 8 );
    }
    *p++ = (std::uint8_t)index;
    return( p );
}

static std::uint8_t *putFrameDatum( std::uint8_t *p, std::uint8_t method, std::uint16_t datum )
{
    switch( method ) {
    case FRAME_SEG:
    case FRAME_GRP:
    case FRAME_EXT:
        return( putIndex( p, datum ) );
    case FRAME_ABS:
        return( put16le( p, datum ) );
    }
    /*
     * for FRAME_LOC, FRAME_TARG, and FRAME_NONE there is nothing to output
     */
    return( p );
}

static std::uint8_t *putTargetDatum( std::uint8_t *p, std::uint8_t method, std::uint16_t datum )
{
    if( (method & 0x03) == TARGET_ABS ) {
        return( put16le( p, datum ) );
    }
    return( putIndex( p, datum ) );
}

std::uint16_t FixGenLRef( logref *log, std::uint8_t *buf, int type )
/******************************************************/
{
    std::uint8_t      *p;
    std::uint8_t      target;


    /*
     * According to the discussion on p102 of the Intel OMF document, we
     * cannot just arbitrarily write fixups without a displacment if their
     * displacement field is 0.  So we use the is_secondary field.
     */
    target = log->target;
    if( log->target_offset == 0 && log->is_secondary ) {
        target |= 0x04;
    }
    p = buf;
    *p++ = ( log->frame << 4 ) | ( target );
    p = putFrameDatum( p, log->frame, log->frame_datum );
    p = putTargetDatum( p, target, log->target_datum );
    if( (target & 0x04) == 0 ) {
        if( type == FIX_GEN_MS386 ) {
            p = put32le( p, (std::uint32_t)log->target_offset );
        } else {
            p = put16le( p, (std::uint16_t)log->target_offset );
        }
    }
    return( (std::uint16_t)( p - buf ) );
}

std::uint16_t FixGenPRef( physref *ref, std::uint8_t *buf, int type )
/*******************************************************/
{
    std::uint8_t      *p;

    (void)type;
    p = put16le( buf, ref->frame );
    p = put16le( p, (std::uint16_t)ref->offset );
    return( (std::uint16_t)( p - buf ) );
}

std::uint16_t FixGenRef( logphys *ref, int is_logical, std::uint8_t *buf, int type )
/**********************************************************************/
{
    if( is_logical ) {
        return( FixGenLRef( &ref->log, buf, type ) );
    }
    return( FixGenPRef( &ref->phys, buf, type ) );
}

std::uint16_t FixGenFix( fixuprec *fix, std::uint8_t *buf, int type )
/*******************************************************/
{
    std::uint8_t      *p;
    std::uint8_t      byte;
    std::uint16_t     data_rec_offset;

    p = buf;
    byte = fix->self_relative ? 0x80 : 0xc0;    /* explicit fixup */
    switch( fix->loc_method ) {
    case FIX_LO_BYTE:
        byte |= ( LOC_OFFSET_LO << 2 );
        break;
    case FIX_OFFSET:
        if( fix->loader_resolved ) {
            byte |= ( LOC_OFFSET_LOADER << 2 );
        } else {
            byte |= ( LOC_OFFSET << 2 );
        }
        break;
    case FIX_BASE:
        byte |= ( LOC_BASE << 2 );
        break;
    case FIX_POINTER:
        byte |= ( LOC_BASE_OFFSET << 2 );
        break;
    case FIX_HI_BYTE:
        byte |= ( LOC_OFFSET_HI << 2 );
        break;
    case FIX_OFFSET386:
        if( fix->loader_resolved ) {
            byte |= ( LOC_OFFSET_LOADER_32 << 2 );
        } else {
            byte |= ( LOC_OFFSET_32 << 2 );
        }
        break;
    case FIX_POINTER386:
        byte |= ( LOC_BASE_OFFSET_32 << 2 );
        break;
    default:
        break;
    }
    data_rec_offset = (std::uint16_t)fix->loc_offset;
    byte |= data_rec_offset >> 8;
    *p++ = byte;
    *p++ = (std::uint8_t)data_rec_offset;
    p += FixGenLRef( &fix->lr, p, type );
    return( (std::uint16_t)( p - buf ) );
}

}  // namespace cb_wasm
