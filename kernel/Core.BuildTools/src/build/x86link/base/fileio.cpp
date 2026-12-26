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
* Description:  POSIX conforming versions of the linker i/o functions.
*
****************************************************************************/


#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#if defined( _WIN32 )
#include <process.h>
#include <conio.h>
#endif
#include <errno.h>
#include "wio.h"
#include "build/x86link/link/linkstd.h"
#include "build/x86link/link/link.hpp"   /* CodeBreaker: the link's state */
#include "build/x86link/objects/objio.h"
#include "build/x86link/base/fileio.h"
#include "build/tool_files.hpp"
#include "build/tool_folder.hpp"

#include <array>
#include "build/x86link/link/run_state.hpp"
#include "clibext.h"


namespace {

struct NtIoState {
    int         open_files = 0;         // the number of open files
    unsigned    last_result = 0;
    bool        caught_break = false;   // set to true if break hit.
};

NtIoState &state()
{
    return cb_wlink::RunState::part<NtIoState>();
}

}  // namespace

static constexpr int TOOMANY = EMFILE;

// A file the host gives in memory (build/tool_files.hpp) has a handle no file of the disk has: its place among the open ones, from here on.
static constexpr int kFirstInMemory = 0x40000000;

static cb::build::tool_files::Reading *in_memory( int handle )
{
    cb::build::tool_files::Table *table = cb::build::tool_files::slot();
    if( handle < kFirstInMemory || table == nullptr )
        return( nullptr );
    return( &table->open[static_cast<size_t>( handle - kFirstInMemory )] );
}

void TrapBreak( int sig_num )
/***************************/
{
    sig_num = sig_num;          // to avoid a warning, will be optimized out.
    state().caught_break = true;
}

void CheckBreak(Link& link)
/*********************/
{
    NtIoState &st = state();
    if( st.caught_break ) {
        st.caught_break = false;                  /* prevent recursion */
        LnkMsg(link,  FTL+MSG_BREAK_HIT, nullptr );    /* suicides */
    }
}

void SetBreak( void )
/*******************/
{
}

void RestoreBreak( void )
/***********************/
{
}

void LnkFilesInit( void )
/***********************/
{
    NtIoState &st = state();
    st.open_files = 0;
    st.caught_break = false;
}

void PrintIOError(Link& link,  unsigned msg, const char *types, const char *name )
/********************************************************************/
{
    LnkMsg(link,  msg, types, name, strerror( errno ) );
}

static int DoOpen(Link& link,  const char *name, unsigned mode, bool isexe )
/**************************************************************/
{
    NtIoState &st = state();
    int     h;
    int     perm;

    CheckBreak(link);
    if( mode == O_RDONLY ) {
        if( const std::string_view *bytes = cb::build::tool_files::find( cb::build::tool_folder::resolve( name ) ) ) {
            auto &open_files = cb::build::tool_files::slot()->open;
            open_files.push_back( { *bytes, 0 } );
            return( kFirstInMemory + static_cast<int>( open_files.size() - 1 ) );
        }
    }
    mode |= O_BINARY;
    perm = PMODE_RW;
    if( isexe )
        perm = PMODE_RWX;
    for( ;; ) {
        if( st.open_files >= MAX_OPEN_FILES )
            CleanCachedHandles(link);
        h = open( cb::build::tool_folder::resolve( name ).c_str(), mode, perm );
        if( h != -1 ) {
            st.open_files++;
            break;
        }
        if( errno != TOOMANY )
            break;
        if( !CleanCachedHandles(link) ) {
            break;
        }
    }
    return( h );
}

f_handle QOpenR(Link& link,  const char *name )
/*********************************/
{
    int     h;

    h = DoOpen(link,  name, O_RDONLY, false );
    if( h != -1 )
        return( h );
    LnkMsg(link,  FTL+MSG_CANT_OPEN, "12", name, strerror( errno ) );
    return( NIL_FHANDLE );
}

f_handle QOpenRW(Link& link,  const char *name )
/**********************************/
{
    int     h;

    h = DoOpen(link,  name, O_RDWR | O_CREAT | O_TRUNC, false );
    if( h != -1 )
        return( h );
    LnkMsg(link,  FTL+MSG_CANT_OPEN, "12", name, strerror( errno ) );
    return( NIL_FHANDLE );
}

f_handle ExeCreate(Link& link,  const char *name )
/************************************/
{
    int     h;

    h = DoOpen(link,  name, O_RDWR | O_CREAT | O_TRUNC, true );
    if( h != -1 )
        return( h );
    LnkMsg(link,  FTL+MSG_CANT_OPEN, "12", name, strerror( errno ) );
    return( NIL_FHANDLE );
}

f_handle ExeOpen(Link& link,  const char *name )
/**********************************/
{
    int     h;

    h = DoOpen(link,  name, O_RDWR, true );
    if( h != -1 )
        return( h );
    LnkMsg(link,  FTL+MSG_CANT_OPEN, "12", name, strerror( errno ) );
    return( NIL_FHANDLE );
}

#if defined( _MSC_VER ) && defined( _WIN64 )
static ssize_t  posix_read( int fildes, void *buffer, size_t nbyte )
{
    unsigned    read_len;
    unsigned    amount;
    size_t      size;

    amount = INT_MAX;
    size = 0;
    while( nbyte > 0 ) {
        if( amount > nbyte )
            amount = static_cast<unsigned>( nbyte );
        read_len = _read( fildes, buffer, amount );
        if( read_len == static_cast<unsigned>( -1 ) ) {
            return( static_cast<ssize_t>( -1 ) );
        }
        size += read_len;
        if( read_len != amount ) {
            break;
        }
        buffer = static_cast<char *>( buffer ) + amount;
        nbyte -= amount;
    }
    return( size );
}

static ssize_t  posix_write( int fildes, void const *buffer, size_t nbyte )
{
    unsigned    write_len;
    unsigned    amount;
    size_t      size;

    amount = INT_MAX;
    size = 0;
    while( nbyte > 0 ) {
        if( amount > nbyte )
            amount = static_cast<unsigned>( nbyte );
        write_len = _write( fildes, buffer, amount );
        if( write_len == static_cast<unsigned>( -1 ) ) {
            return( static_cast<ssize_t>( -1 ) );
        }
        size += write_len;
        if( write_len != amount ) {
            break;
        }
        buffer = static_cast<const char *>( buffer ) + amount;
        nbyte -= amount;
    }
    return( size );
}
#else
#define posix_read      read
#define posix_write     write
#endif

size_t QRead(Link& link,  f_handle file, void *buffer, size_t len, const char *name )
/***********************************************************************/
/* read into far memory */
{
    size_t      h;

    CheckBreak(link);
    if( auto *kept = in_memory( file ) )
        return( kept->read( buffer, len ) );
    h = posix_read( file, buffer, len );
    if( h == IOERROR ) {
        LnkMsg(link,  ERR+MSG_IO_PROBLEM, "12", name, strerror( errno ) );
    }
    return( h );
}

size_t QWrite(Link& link,  f_handle file, const void *buffer, size_t len, const char *name )
/******************************************************************************/
/* write from far memory */
{
    size_t      h;
    std::array<char, RESOURCE_MAX_SIZE> rc_buff;

    if( len == 0 )
        return( 0 );


    CheckBreak(link);
    h = posix_write( file, buffer, len );
    if( name != nullptr ) {
        if( h == IOERROR ) {
            LnkMsg(link,  ERR+MSG_IO_PROBLEM, "12", name, strerror( errno ) );
        } else if( static_cast<unsigned>( h ) != len ) {
            Msg_Get( MSG_IOERRLIST_7, rc_buff.data() );
            LnkMsg(link,  (FTL+MSG_IO_PROBLEM) & ~OUT_MAP, "12", name, rc_buff.data() );
        }
    }
    return( h );
}

extern const char NLSeq[3] = { "\r\n" };   // (a constant)

void QWriteNL(Link& link,  f_handle file, const char *name )
/**********************************************/
{
    QWrite(link,  file, NLSeq, sizeof( NLSeq ) - 1, name );
}

void QClose(Link& link,  f_handle file, const char *name )
/********************************************/
/* file close */
{
    int         h;

    CheckBreak(link);
    if( in_memory( file ) != nullptr )      // (its bytes are the host's)
        return;
    h = close( file );
    state().open_files--;
    if( h != -1 )
        return;
    LnkMsg(link,  ERR+MSG_IO_PROBLEM, "12", name, strerror( errno ) );
}

long QLSeek(Link& link,  f_handle file, long position, int start, const char *name )
/**********************************************************************/
{
    long    h;

    CheckBreak(link);
    if( auto *kept = in_memory( file ) ) {
        const long from = start == SEEK_SET ? 0 : static_cast<long>( start == SEEK_CUR ? kept->at : kept->bytes.size() );
        kept->at = static_cast<size_t>( from + position );
        return( from + position );
    }
    h = lseek( file, position, start );
    if( h == -1L
      && name != nullptr ) {
        LnkMsg(link,  ERR+MSG_IO_PROBLEM, "12", name, strerror( errno ) );
    }
    return( h );
}

void QSeek(Link& link,  f_handle file, unsigned long position, const char *name )
/*******************************************************************/
{
    QLSeek(link,  file, position, SEEK_SET, name );
}

unsigned long QPos(Link& link,  f_handle file )
/*********************************/
{
    CheckBreak(link);
    if( auto *kept = in_memory( file ) )
        return( static_cast<unsigned long>( kept->at ) );
    return( lseek( file, 0L, SEEK_CUR ) );
}

unsigned long QFileSize( f_handle file )
/**************************************/
{
    long        result;

    if( auto *kept = in_memory( file ) )
        return( static_cast<unsigned long>( kept->bytes.size() ) );
    result = filelength( file );
    if( result == -1L ) {
        result = 0;
    }
    return( result );
}

void QDelete(Link& link,  const char *name )
/******************************/
{
    int   h;

    if( name == nullptr )
        return;
    h = remove( cb::build::tool_folder::resolve( name ).c_str() );
    if( h == -1
      && errno != ENOENT ) { /* file not found is OK */
        LnkMsg(link,  ERR+MSG_IO_PROBLEM, "12", name, strerror( errno ) );
    }
}

bool QReadStr(Link& link,  f_handle file, char *dest, size_t size, const char *name )
/***********************************************************************/
/* quick read string (for reading directive file) */
{
    bool            eof;
    char            ch;
    size_t          len;

    eof = false;
    while( --size > 0 ) {
        len = QRead(link,  file, &ch, 1, name );
        if( len == 0
          || len == IOERROR ) {
            eof = true;
            break;
        } else if( ch != '\r' ) {
            *dest++ = ch;
        }
        if( ch == '\n' ) {
            break;
        }
    }
    *dest = '\0';
    return( eof );
}

bool QIsDevice( f_handle file )
/*****************************/
{
    return( in_memory( file ) == nullptr && isatty( file ) != 0 );
}

static f_handle NSOpen(Link& link,  const char *name, unsigned mode )
/*******************************************************/
{
    int         h;

    h = DoOpen(link,  name, mode, false );
    state().last_result = static_cast<unsigned>( h );
    if( h != -1 )
        return( h );
    return( NIL_FHANDLE );
}

f_handle QObjOpen( Link& link, const char *name )
/***********************************/
{
    return( NSOpen(link,  name, O_RDONLY ) );
}

f_handle TempFileOpen(Link& link,  const char *name )
/***************************************/
{
    return( NSOpen(link,  name, O_RDWR ) );
}

bool QModTime( const char *name, time_t *time )
/*********************************************/
{
    int         result;
    struct stat buf;

    const std::string named = cb::build::tool_folder::resolve( name );
    if( cb::build::tool_files::find( named ) != nullptr ) {
        *time = ::time( nullptr );
        return( false );
    }
    result = stat( named.c_str(), &buf );
    *time = buf.st_mtime;
    return( result != 0 );
}

time_t QFModTime( int handle )
/****************************/
{
    struct stat buf;

    if( in_memory( handle ) != nullptr )
        return( ::time( nullptr ) );
    fstat( handle, &buf );
    return( buf.st_mtime );
}

int WaitForKey( void )
/********************/
{
    return( getch() );
}
