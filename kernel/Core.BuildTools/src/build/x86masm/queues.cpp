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
* Description:  Output OBJ queues routines
*
****************************************************************************/

#include "build/x86masm/base.h"
#include "build/x86masm/asmglob.h"
#include "build/x86masm/mangle.h"
#include "build/x86masm/directiv.h"
#include "build/x86masm/omfobjre.h"
#include "build/x86masm/omfqueue.h"
#include "build/x86masm/queues.h"
#include "build/x86masm/omfgen.h"
#include "build/x86masm/run.h"

namespace cb_wasm {

static void QAddItem( qdesc **queue, void *data )
/***********************************************/
{
    queuenode   *node;

    node = MemAllocSafe( sizeof( queuenode ) );
    node->data = data;
    if( *queue == nullptr ) {
        *queue = MemAllocSafe( sizeof( qdesc ) );
        QInit( *queue );
    }
    QEnqueue( *queue, node );
}

static int QCount( qdesc *q )
/****************************
 * count the # of entries in the queue
 * if the retval is -1 then we have an error
 */
{
    std::uint32_t       count;
    queuenode           *node;

    count = 0;
    if( q != nullptr ) {
        for( node = q->head; node != nullptr; node = node->next ) {
            count++;
            if( count > INT_MAX ) {
                return( -1 );
            }
        }
    }
    return( (int)count );
}

namespace {

// What this file keeps for a run.
struct State {
    qdesc   *LnameQueue  = nullptr;   // queue of LNAME structs
    qdesc   *PubQueue    = nullptr;   // queue of pubdefs
    qdesc   *AliasQueue  = nullptr;   // queue of aliases
    qdesc   *LinnumQueue = nullptr;   // queue of linnum_data structs
    char **NameArray;
    queuenode *alias_node = nullptr;
};

State& state() { return Run::part<State>(); }

}  // namespace

const char *NameGet( std::uint16_t hdl )
/*********************************
 * OMF output callback routine
 */
{
    return( state().NameArray[hdl] );
}

void AddPublicData( dir_node_handle dir )
/***************************************/
{
    dir->sym.is_public = true;
    QAddItem( &state().PubQueue, dir );
}

void AddPublicProc( dir_node_handle dir )
/***************************************/
{
    QAddItem( &state().PubQueue, dir );
}

bool GetPublicData()
/************************/
{
    obj_rec_handle  objr;
    queuenode       *start;
    queuenode       *curr;
    queuenode       *last;
    dir_node_handle curr_seg;
    dir_node_handle dir;
    pubdef_data     *d;
    unsigned char   cmd;
    name_handle     i;

    if( state().PubQueue == nullptr )
        return( false );

    for( start = state().PubQueue->head; start != nullptr; start = last ) {
        dir = (dir_node_handle)start->data;
        cmd = static_cast<std::uint8_t>( ( dir->sym.is_public ) ? CMD_PUBDEF : CMD_STATIC_PUBDEF );
        objr = ObjNewRec( cmd );
        objr->is_32 = 0;
        objr->u.pubdef.free_pubs = 1;
        objr->u.pubdef.num_pubs = 0;
        objr->u.pubdef.base.frame = 0;
        objr->u.pubdef.base.grp_idx = 0;
        objr->u.pubdef.base.seg_idx = 0;
        curr_seg = (dir_node_handle)dir->sym.segment;
        if( curr_seg != nullptr ) {
            objr->u.pubdef.base.seg_idx = curr_seg->e.seginfo->idx;
            if( curr_seg->e.seginfo->group != nullptr ) {
                objr->u.pubdef.base.grp_idx = ((dir_node_handle)curr_seg->e.seginfo->group)->e.grpinfo->idx;
            }
        }
        for( curr = start; curr != nullptr; curr = curr->next ) {
            if( objr->u.pubdef.num_pubs > MAX_PUB_SIZE )
                break;
            dir = (dir_node_handle)curr->data;
            if( (dir_node_handle)dir->sym.segment != curr_seg )
                break;
            if( dir->sym.state == SYM_PROC ) {
                if( dir->sym.is_public ) {
                    if( cmd == CMD_STATIC_PUBDEF ) {
                        break;
                    }
                } else {
                    if( cmd == CMD_PUBDEF ) {
                        break;
                    }
                }
            } else {
                if( cmd == CMD_STATIC_PUBDEF ) {
                    break;
                }
            }
            if( dir->sym.offset > 0xffffUL ) {
                objr->is_32 = 1;
            }
            objr->u.pubdef.num_pubs++;
        }
        last = curr;

        d = MemAllocSafe( objr->u.pubdef.num_pubs * sizeof( pubdef_data ) );
        objr->u.pubdef.pubs = d;
        state().NameArray = MemAllocSafe( objr->u.pubdef.num_pubs * sizeof( char * ) );
        for( i = 0, curr = start; curr != last; curr = curr->next, ++i ) {
            dir = (dir_node_handle)curr->data;
            state().NameArray[i] = Mangle( &dir->sym );
            d->name = i;
            if( dir->sym.state != SYM_CONST ) {
                d->offset = dir->sym.offset;
            } else {
                if( dir->e.constinfo->tokens[0].token_class != TC_NUM  ) {
                    AsmWarn( 2, PUBLIC_CONSTANT_NOT_NUMERIC );
                    d->offset = 0;
                } else {
                    d->offset = dir->e.constinfo->tokens[0].u.value;
                }
            }
            d->type.idx = 0;
            ++d;
        }
        d = objr->u.pubdef.pubs;
        write_record( objr, true );
        for( i = 0; i < objr->u.pubdef.num_pubs; i++ ) {
            MemFree( state().NameArray[i] );
        }
        MemFree( state().NameArray );
    }
    return( true );
}

static void FreePubQueue()
/******************************/
{
    if( state().PubQueue != nullptr ) {
        while( state().PubQueue->head != nullptr ) {
            MemFree( QDequeue( state().PubQueue ) );
        }
        MemFree( state().PubQueue );
    }
}

void AddAliasData( char *data )
/*****************************/
{
    QAddItem( &state().AliasQueue, data );
}

char *GetAliasData( bool first )
/******************************/
{
    char                *p;

    if( state().AliasQueue == nullptr )
        return( nullptr );
    if( first )
        state().alias_node = state().AliasQueue->head;
    if( state().alias_node == nullptr )
        return( nullptr );
    p = static_cast<char *>( state().alias_node->data );
    state().alias_node = state().alias_node->next;
    return( p );
}

static void FreeAliasQueue()
/********************************/
{
    if( state().AliasQueue != nullptr ) {
        while( state().AliasQueue->head != nullptr ) {
            queuenode   *node;

            node = QDequeue( state().AliasQueue );
            MemFree( node->data );
            MemFree( node );
        }
        MemFree( state().AliasQueue );
    }
}

void AddLnameData( dir_node_handle dir )
/**************************************/
{
    QAddItem( &state().LnameQueue, dir );
}

bool GetLnameData( obj_rec_handle objr )
/**************************************/
{
    queuenode       *curr;
    dir_node_handle dir;
    size_t          len;

    if( state().LnameQueue == nullptr )
        return( false );

    len = 0;
    for( curr = state().LnameQueue->head; curr != nullptr ; curr = curr->next ) {
        dir = (dir_node_handle)(curr->data);
        len += strlen( dir->sym.name ) + 1;
    }
    ObjAllocData( objr, (std::uint16_t)len );
    for( curr = state().LnameQueue->head; curr != nullptr ; curr = curr->next ) {
        dir = (dir_node_handle)curr->data;
        len = strlen( dir->sym.name );
        ObjPutName( objr, dir->sym.name, (std::uint8_t)len );
        objr->u.lnames.num_names++;
        switch( dir->sym.state ) {
        case SYM_GRP:
            dir->e.grpinfo->idx = objr->u.lnames.num_names;
            break;
        case SYM_SEG:
            dir->e.seginfo->idx = objr->u.lnames.num_names;
            break;
        case SYM_CLASS_LNAME:
            dir->e.lnameinfo->idx = objr->u.lnames.num_names;
            break;
        }
    }
    return( true );
}

static void FreeLnameQueue()
/********************************/
{
    dir_node_handle dir;
    queuenode       *node;

    if( state().LnameQueue != nullptr ) {
        while( state().LnameQueue->head != nullptr ) {
            node = QDequeue( state().LnameQueue );
            dir = (dir_node_handle)node->data;
            if( dir->sym.state == SYM_CLASS_LNAME ) {
                MemFree( dir->e.lnameinfo );
                MemFree( dir->sym.name );
                MemFree( dir );
            }
            MemFree( node );
        }
        MemFree( state().LnameQueue );
    }
}

void AddLinnumData( line_num_info *data )
/***************************************/
{
    QAddItem( &state().LinnumQueue, data );
}

int GetLinnumData( int limit, linnum_data **ldata, bool *need32 )
/***************************************************************/
{
    queuenode       *node;
    line_num_info   *node_data;
    int             count;
    int             i;

    count = QCount( state().LinnumQueue );
    if( count <= 0 )
        return( 0 );
    if( limit > count )
        limit = count;
    *need32 = false;
    *ldata = MemAllocSafe( limit * sizeof( linnum_data ) );
    for( i = 0; i < limit; i++ ) {
        node = QDequeue( state().LinnumQueue );
        node_data = (line_num_info *)(node->data);
        if( *ldata != nullptr ) {
            (*ldata)[i].number = node_data->number;
            (*ldata)[i].offset = node_data->offset;
            if( node_data->offset > 0xffffUL ) {
                *need32 = true;
            }
        }
        MemFree( node_data );
        MemFree( node );
    }
    return( limit );
}

static void FreeLinnumQueue()
/*********************************/
{
    queuenode *node;

    if( state().LinnumQueue != nullptr ) {
        while( state().LinnumQueue->head != nullptr ) {
            node = QDequeue( state().LinnumQueue );
            MemFree( node->data );
            MemFree( node );
        }
        MemFree( state().LinnumQueue );
    }
}

void FreeAllQueues()
/************************/
{
    FreeLinnumQueue();
    FreePubQueue();
    FreeAliasQueue();
    FreeLnameQueue();
}

}  // namespace cb_wasm
