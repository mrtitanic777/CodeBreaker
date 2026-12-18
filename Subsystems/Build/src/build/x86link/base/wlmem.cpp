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
* Description:  Linker message output.
*
****************************************************************************/

#include <cstdio>
#include <cstdlib>
#include <cstring>
#if defined( __WATCOMC__ )
    #include <malloc.h>     /* necessary for __(n/f)memneed */
#endif
#include "build/x86link/link/linkstd.h"
#include "build/x86link/link/link.hpp"   /* CodeBreaker: the link's state */
#include "build/x86link/symbols/library.h"
#include "build/x86link/base/virtmem.h"
#include "build/x86link/fixups/reloc.h"
#include "build/x86link/base/objcache.h"
#include "memfuncs.h"
#include "trmem.h"




static bool CacheRelease(Link& link)
/******************************/
{
    return( DumpObjCache(link) || DiscardDicts(link) );     /* .. discard dictionarys */
}

void LnkMemInit( void )
/*********************/
{
}


void LnkMemFini( void )
/*********************/
{
}

static void *check_nomem(Link& link,  void *ptr )
{
    if( ptr == nullptr ) {
        LnkMsg(link,  FTL + MSG_NO_DYN_MEM, nullptr );       // see note 1 below
    }
    return( ptr );
}

static void *doAlloc(Link& link,  size_t size )
{
    void    *ptr;

    for( ;; ) {
        ptr = malloc( size );
        if( ptr != nullptr
          || !FreeUpMemory(link,  false ) ) {
            break;
        }
    }
    return( ptr );
}

TRMEMAPI( MemAlloc )
void *MemAlloc(Link& link,  size_t size )
/***************************/
{
    void    *ptr;

    ptr = doAlloc(link,  size );
    if( ptr != nullptr )
        memset( ptr, 0, size );
    return( ptr );
}

TRMEMAPI( MemAllocSafe )
void *MemAllocSafe(Link& link,  size_t size )
/*******************************/
{
    void            *ptr;

    ptr = check_nomem(link,  doAlloc(link,  size ) );
    return( memset( ptr, 0, size ) );
}

static char *doStrdup(Link& link,  const char *str )
/**************************************/
{
    char            *ptr;

    for( ;; ) {
        ptr = strdup( str );
        if( ptr != nullptr
          || !FreeUpMemory(link,  false ) ) {
            break;
        }
    }
    return( ptr );
}

TRMEMAPI( MemStrdupSafe )
char *MemStrdupSafe(Link& link,  const char *str )
/************************************/
{
    return( static_cast<char *>( check_nomem(link,  doStrdup(link,  str ) ) ) );
}

static void *doRealloc(Link& link,  void *src, size_t size )
/***********************************************
 * reallocate a block of memory.
 * Notes for MemRealloc
 * NOTE 1: we don't want to call FreeUpMemory, since that does a permshrink
 * and this function is called from permshrink
 */
{
    void    *ptr;

    for( ;; ) {
        ptr = realloc( src, size );
        if( ptr != nullptr
          || !FreeUpMemory(link,  true ) ) {
            break;
        }
    }
    return( ptr );
}

TRMEMAPI( MemRealloc )
void *MemRealloc(Link& link,  void *src, size_t size )
/****************************************/
{
    return( doRealloc(link,  src, size ) );
}

TRMEMAPI( MemReallocSafe )
void *MemReallocSafe(Link& link,  void *src, size_t size )
/********************************************/
{
    return( check_nomem(link,  doRealloc(link,  src, size ) ) );
}

TRMEMAPI( MemFree )
void MemFree( void *p )
/************************/
{
    free( p );
}

TRMEMAPI( MemToStringSafe )
char *MemToStringSafe(Link& link,  const void *mem, size_t size )
/***************************************************/
{
    char            *ptr;

    ptr = static_cast<char *>( check_nomem(link,  doAlloc(link,  size + 1 ) ) );
    memcpy( ptr, mem, size );
    ptr[size] = '\0';
    return( ptr );
}

int ValidateMem( void )
/*********************/
{
    return( true );
}


bool FreeUpMemory(Link& link,  bool skip )
/*****************************
 * The MemRealloc.. function uses skip = true to skip PermShrink, which
 * calls the MemRealloc function, which would cause "infinite" recursion.
 */
{
    if( !skip ) {
        if( PermShrink() ) {
            return( true );
        }
    }
    return( CacheRelease(link) || SwapOutVirt() || SwapOutRelocs(link) );
}

#if defined( __WATCOMC__ )
int __nmemneed( size_t amount )
/*****************************/
{
    /* unused parameters */ (void)amount;

    return( FreeUpMemory( false ) );
}
#endif
