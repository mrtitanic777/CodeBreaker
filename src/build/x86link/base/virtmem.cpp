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
* Description:  Virtual memory support for linker.
*
****************************************************************************/


#include <stdlib.h>
#include <string.h>
#include <cstddef>
#include <vector>
#include "build/x86link/link/linkstd.h"
#include "build/x86link/link/link.hpp"   /* CodeBreaker: the link's state */
#include "build/x86link/base/virtmem.h"
#include "build/x86link/link/run_state.hpp"


namespace {


constexpr std::size_t TINY_ALLOC_CUTOFF = _2K;

struct vmemblock {
    vmemblock           *next;
    vmemblock           *prev;
    char                mem[1];
};


// what the virtual memory keeps for one run of the linker
struct VirtState {
    vmemblock       *VMemBlocks;
};

VirtState &virt_state()
{
    return cb_wlink::RunState::part<VirtState>();
}


} // namespace



void     VirtMemInit( void )
/**************************/
{
    VirtState &vs = virt_state();

    vs.VMemBlocks = nullptr;
}

virt_mem AllocStg(Link& link,  virt_mem_size size )
/*************************************/
{
    VirtState &vs = virt_state();

    vmemblock * ptr;

    if( size == 0 )
        return( 0 );
    if( size < TINY_ALLOC_CUTOFF ) {
        ptr = static_cast<vmemblock *>( PermAlloc( link, size + sizeof( vmemblock ) - 1 ) );
        ptr->next = ptr;
    } else {
        ptr = static_cast<vmemblock *>( MemAllocSafe(link,  size + sizeof( vmemblock ) - 1 ) );
        ptr->prev = nullptr;
        ptr->next = vs.VMemBlocks;
        if( vs.VMemBlocks != nullptr ) {
            vs.VMemBlocks->prev = ptr;
        }
        vs.VMemBlocks = ptr;
    }
    return( ptr->mem );
}

void     ReleaseInfo( virt_mem stg )
/**********************************/
{
    VirtState &vs = virt_state();
    vmemblock * ptr;

    if( stg == nullptr )
        return;
    if( vs.VMemBlocks == nullptr )
        return;
    ptr = reinterpret_cast<vmemblock *>( stg - offsetof( vmemblock, mem ) );
    if( ptr->next == ptr )
        return;
    if( ptr->prev == nullptr ) {
        vs.VMemBlocks = ptr->next;
        if( vs.VMemBlocks != nullptr ) {
            vs.VMemBlocks->prev = nullptr;
        }
    } else {
        ptr->prev->next = ptr->next;
        if( ptr->next != nullptr ) {
            ptr->next->prev = ptr->prev;
        }
    }
    MemFree( ptr );
}

bool     SwapOutVirt( void )
/**************************/
{
    return( false );
}

void FreeVirtMem( void )
/**********************/
{
    VirtState       &vs = virt_state();

    FreeList( vs.VMemBlocks );
    vs.VMemBlocks = nullptr;
}
