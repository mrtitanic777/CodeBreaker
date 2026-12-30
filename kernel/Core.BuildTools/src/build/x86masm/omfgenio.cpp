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
* Description:  OMF (Object Module Format) I/O.
*
****************************************************************************/

#include "build/x86masm/base.h"
#include "build/x86masm/asmglob.h"
#include "build/x86masm/omfgenio.h"
#include "build/x86masm/omfobjre.h"
#include "build/x86masm/run.h"

namespace cb_wasm {

#define OBJ_BUFFER_SIZE 0x1000      /* 4k (must be less than 64k) */

struct ObjectState {
    std::uint16_t     length;     /* number of bytes written since rec header     */
    std::uint16_t     in_buf;     /* number of bytes in buffer                    */
    std::uint8_t      checksum;   /* for current record                           */
    std::uint8_t      in_rec : 1; /* a record is open                             */
    std::uint8_t      buffer[1];  /* for writing                                  */
};
namespace {

// What this file keeps for a run.
struct State {
    ObjectState *pobjState;
};

State& state() { return Run::part<State>(); }

}  // namespace

std::uint16_t get16le( std::uint8_t *p )
/***************************
 * read unaligned 16-bit LE data
 */
{
    std::uint16_t u16;

    ((std::uint8_t *)&u16)[0] = *p++;
    ((std::uint8_t *)&u16)[1] = *p++;
    return( u16 );
}

std::uint32_t get32le( std::uint8_t *p )
/***************************
 * read unaligned 32-bit LE data
 */
{
    std::uint32_t u32;

    ((std::uint8_t *)&u32)[0] = *p++;
    ((std::uint8_t *)&u32)[1] = *p++;
    ((std::uint8_t *)&u32)[2] = *p++;
    ((std::uint8_t *)&u32)[3] = *p++;
    return( u32 );
}

std::uint8_t *put16le( std::uint8_t *p, std::uint16_t word )
/****************************************
 * write unaligned 16-bit LE data
 */
{
    *p++ = ((std::uint8_t *)&word)[0];
    *p++ = ((std::uint8_t *)&word)[1];
    return( p );
}

std::uint8_t *put32le( std::uint8_t *p, std::uint32_t dword )
/****************************************
 * write unaligned 32-bit LE data
 */
{
    *p++ = ((std::uint8_t *)&dword)[0];
    *p++ = ((std::uint8_t *)&dword)[1];
    *p++ = ((std::uint8_t *)&dword)[2];
    *p++ = ((std::uint8_t *)&dword)[3];
    return( p );
}

/*
    Routines for buffered writing of an object file
*/

static void safeWrite( const std::uint8_t *buf, std::uint16_t len )
{
    run().object.append( reinterpret_cast<const char *>( buf ), len );
}

void ObjWriteOpen()
/*****************/
{
    run().object.clear();
    state().pobjState = MemAllocSafe( sizeof( *state().pobjState ) + OBJ_BUFFER_SIZE );
    state().pobjState->in_buf = 0;
    state().pobjState->in_rec = false;
}

void ObjWriteClose( bool del )
/****************************/
{
    if( state().pobjState->in_rec ) {
        ObjWEndRec();
    }
    MemFree( state().pobjState );
    state().pobjState = nullptr;
    const std::string obj_name = file_named( run().object_name, OBJ_EXT );
    if( del ) {
        remove_file( obj_name );    // (one made before)
        return;
    }
    if( !write_file( obj_name, run().object ) ) {
        Fatal( CANNOT_OPEN_FILE, obj_name.c_str() );
    }
}

void ObjWBegRec( std::uint8_t command )
/*******************************/
{
    std::uint8_t  buf[3];


    buf[0] = command;
    buf[1] = 0;
    buf[2] = 0;
    safeWrite( buf, 3 );
    state().pobjState->in_rec = true;
    state().pobjState->checksum = command;
    state().pobjState->in_buf = 0;
    state().pobjState->length = 0;
}

static void objWFlushBuffer()
/*********************************/
{
    std::uint16_t len_to_write;
    std::uint8_t  checksum;
    std::uint8_t  *p;

    len_to_write = state().pobjState->in_buf;
    if( len_to_write == 0 )
        return;
    checksum = state().pobjState->checksum;
    for( p = state().pobjState->buffer; p < state().pobjState->buffer + len_to_write; ++p ) {
        checksum += *p;
    }
    state().pobjState->checksum = checksum;
    state().pobjState->length += len_to_write;
    safeWrite( state().pobjState->buffer, len_to_write );
    state().pobjState->in_buf = 0;
}

void ObjWEndRec()
/*********************/
{
    std::uint16_t length;
    std::uint8_t  checksum;


    if( state().pobjState->in_buf > 0 ) {
        objWFlushBuffer();
    }
    state().pobjState->length++;                  /* add 1 for checksum byte */
    put16le( (std::uint8_t *)&length, state().pobjState->length );
    checksum = state().pobjState->checksum + ((unsigned char *)&length)[0] + ((unsigned char *)&length)[1];
    checksum = -checksum;
    safeWrite( &checksum, 1 );
        /* back up to length */
    const std::size_t at = run().object.size() - ( state().pobjState->length + 2 );
    memcpy( run().object.data() + at, &length, 2 );            /* write the length */
    state().pobjState->in_rec = false;
}

void ObjWrite8( std::uint8_t byte )
/***************************/
{

    if( state().pobjState->in_buf == OBJ_BUFFER_SIZE ) {
        objWFlushBuffer();
    }
    state().pobjState->buffer[ state().pobjState->in_buf++ ] = byte;
}

void ObjWrite16( std::uint16_t word )
/*****************************/
{

    if( state().pobjState->in_buf >= OBJ_BUFFER_SIZE - 1 ) {
        objWFlushBuffer();
    }
    put16le( state().pobjState->buffer + state().pobjState->in_buf, word );
    state().pobjState->in_buf += 2;
}

void ObjWrite32( std::uint32_t dword )
/******************************/
{

    if( state().pobjState->in_buf >= OBJ_BUFFER_SIZE - 3 ) {
        objWFlushBuffer();
    }
    put32le( state().pobjState->buffer + state().pobjState->in_buf, dword );
    state().pobjState->in_buf += 4;
}

void ObjWriteIndex( std::uint16_t index )
/*********************************/
{
    if( index > 0x7f ) {
        ObjWrite8( 0x80 | ( index >> 8 ) );
    }
    ObjWrite8( index & 0xff );
}

void ObjWrite( const std::uint8_t *buf, std::uint16_t length )
/************************************************/
{
    const std::uint8_t    *write;
    std::uint16_t         amt;


    write = buf;
    for(;;) {
        amt = OBJ_BUFFER_SIZE - state().pobjState->in_buf;
        if( amt >= length ) {
            memcpy( &state().pobjState->buffer[ state().pobjState->in_buf ], write, length );
            state().pobjState->in_buf += length;
            break;
        } else if( amt > 0 ) {
            memcpy( &state().pobjState->buffer[ state().pobjState->in_buf ], write, amt );
            state().pobjState->in_buf += amt;
            write += amt;
            length -= amt;
        }
        objWFlushBuffer();
    }
}

static std::uint8_t checkSum( const std::uint8_t *buf, std::uint16_t length )
/*********************************************************/
{
    std::uint8_t checksum;

    checksum = 0;
    while( length ) {
        checksum += *buf;
        ++buf;
        --length;
    }
    return( checksum );
}

void ObjWriteRec( std::uint8_t command, std::uint16_t length, const std::uint8_t *contents )
/************************************************************************/
/*
    Contents and length don't include checksum
*/
{
    std::uint8_t  buf[3];
    std::uint8_t  checksum;


    checksum  = buf[0] = command;
    checksum += buf[1] = ( length + 1 ) & 0xff;
    checksum += buf[2] = ( length + 1 ) >> 8;
    safeWrite( buf, 3 );
    checksum += checkSum( contents, length );
    safeWrite( contents, length );
    checksum = -checksum;
    safeWrite( &checksum, 1 );
}

}  // namespace cb_wasm
