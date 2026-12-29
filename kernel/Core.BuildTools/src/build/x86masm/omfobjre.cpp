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
#include "build/x86masm/omfobjre.h"
#include "build/x86masm/omfgenio.h"
#include "build/x86masm/omffixup.h"
#include "build/x86masm/run.h"

namespace cb_wasm {

namespace {

// What this file keeps for a run.
struct State {
    carve_t myCarver;
};

State& state() { return Run::part<State>(); }

}  // namespace

void ObjRecInit()
/*********************/
{
    state().myCarver = CarveCreate( sizeof( obj_rec ), 16 );
}

void ObjRecFini()
/*********************/
{
    CarveDestroy( state().myCarver );
}

obj_rec_handle ObjNewRec( std::uint8_t command )
/****************************************/
{
    obj_rec_handle  added;

    added = CarveAlloc( state().myCarver );
    added->command = command;
    added->data = nullptr;
    added->length = 0;
    added->curoff = 0;
    added->is_32 = 0;
    added->free_data = 0;
    return( added );
}

void ObjKillRec( obj_rec_handle objr )
/************************************/
{
    if( objr->free_data && objr->data != nullptr ) {
        ObjDetachData( objr );
    }
    switch( objr->command ) {
    case CMD_FIXUPP:
        {
            fixuprec    *cur;
            fixuprec    *next;

            cur = objr->u.fixupp.fixup;
            while( cur != nullptr ) {
                next = cur->next;
                FixKill( cur );
                cur = next;
            }
        }
        break;
    case CMD_LINNUM:
    case CMD_LINSYM:
        {
            linnum_data *lines;

            lines = objr->u.linnum.lines;
            if( lines != nullptr ) {
                MemFree( lines );
            }
        }
        break;
    case CMD_PUBDEF:
    case CMD_STATIC_PUBDEF:
        if( objr->u.pubdef.free_pubs ) {
            MemFree( objr->u.pubdef.pubs );
        }
        break;
    }
    CarveFree( state().myCarver, objr );
}

void ObjAllocData( obj_rec_handle objr, std::uint16_t len )
/***************************************************/
{
    objr->data = MemAllocSafe( len );
    objr->length = len;
    objr->free_data = 1;
}

void ObjAttachData( obj_rec_handle objr, std::uint8_t *data, std::uint16_t len )
/******************************************************************/
{
    objr->data = data;
    objr->length = len;
    objr->free_data = 0;
}

void ObjDetachData( obj_rec_handle objr )
/***************************************/
{
    if( objr->free_data ) {
        MemFree( objr->data );
    }
    objr->data = nullptr;
    objr->length = 0;
}

std::uint8_t ObjGet8( obj_rec_handle objr )
/***********************************/
{
    return( objr->data[ objr->curoff++ ] );
}

std::uint16_t ObjGet16( obj_rec_handle objr )
/*************************************/
{
    std::uint16_t u16;

    u16 = get16le( objr->data + objr->curoff );
    objr->curoff += 2;
    return( u16 );
}

std::uint32_t ObjGet32( obj_rec_handle objr )
/*************************************/
{
    std::uint32_t u32;

    u32 = get32le( objr->data + objr->curoff );
    objr->curoff += 4;
    return( u32 );
}

std::uint32_t ObjGetEither( obj_rec_handle objr )
/*****************************************/
{
    if( objr->is_32 ) {
        return( ObjGet32( objr ) );
    } else {
        return( ObjGet16( objr ) );
    }
}

std::uint16_t ObjGetIndex( obj_rec_handle objr )
/****************************************/
{
    std::uint16_t index;


    index = ObjGet8( objr );
    if( index > 0x7f ) {
        index = ( ( index & 0x7f ) << 8 ) | ObjGet8( objr );
    }
    return( index );
}

std::uint8_t *ObjGet( obj_rec_handle objr, std::uint16_t len )
/************************************************/
{
    std::uint8_t  *p;


    p = objr->data + objr->curoff;
    objr->curoff += len;
    return( p );
}

void ObjPut8( obj_rec_handle objr, std::uint8_t byte )
/**********************************************/
{
    objr->data[ objr->curoff++ ] = byte;
}

void ObjPut16( obj_rec_handle objr, std::uint16_t word )
/************************************************/
{

    put16le( objr->data + objr->curoff, word );
    objr->curoff += 2;
}

void ObjPut32( obj_rec_handle objr, std::uint32_t dword )
/*************************************************/
{

    put32le( objr->data + objr->curoff, dword );
    objr->curoff += 4;
}

void ObjPutIndex( obj_rec_handle objr, std::uint16_t idx )
/**************************************************/
{
    if( idx > 0x7f ) {
        ObjPut8( objr, ( idx >> 8 ) | 0x80 );
    }
    ObjPut8( objr, idx & 0xff );
}

void ObjPut( obj_rec_handle objr, const std::uint8_t *data, std::uint16_t len )
/*****************************************************************/
{
    memcpy( objr->data + objr->curoff, data, len );
    objr->curoff += len;
}

void ObjPutName( obj_rec_handle objr, const char *name, std::uint8_t len )
/******************************************************************/
{
    ObjPut8( objr, len );
    ObjPut( objr, (std::uint8_t *)name, len );
}

}  // namespace cb_wasm
