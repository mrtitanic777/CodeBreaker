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
* Description:  Dead code elimination routines.
*
****************************************************************************/



#include <cstring>
#include <string>
#include "build/x86link/link/linkstd.h"
#include "build/x86link/link/link.hpp"   /* CodeBreaker: the link's state */
#include "build/x86link/objects/objstrip.h"
#include "build/x86link/link/run_state.hpp"


namespace {

/* data structure used to keep track of all the edges in the call graph */

struct edgelist {
    edgelist    *next;
    union {
        segdata     *seg;
        symbol      *sym;
    } u;
    boolbit     issym       : 1;    // true if contains a symbol
    boolbit     reverse_dir : 1;    // true if edge points in the opposite direction
};

struct StripState {
    edgelist    *FreedEdges;
};

StripState& state()
{
    return cb_wlink::RunState::part<StripState>();
}

/* some handy routines for dealing with edges. */

edgelist *AllocEdge(Link& link)
{
    StripState &st = state();
    edgelist *edge;

    if( st.FreedEdges != nullptr ) {
        edge = st.FreedEdges;
        st.FreedEdges = edge->next;
    } else {
        edge = static_cast<edgelist *>( Pass1Alloc(link,  sizeof( edgelist ) ) );
    }
    std::memset( edge, 0, sizeof( *edge ) );
    return edge;
}

/* keep track of free edges on our own free list */
void FreeEdge( edgelist *edge )
{
    StripState &st = state();
    edge->next = st.FreedEdges;
    st.FreedEdges = edge;
}

/* free a list of edges. */
void FreeEdgeList( edgelist *edge )
{
    if( edge == nullptr )
        return;
    edgelist *listend = edge;
    while( listend->next != nullptr ) {
        listend = listend->next;
    }
    StripState &st = state();
    listend->next = st.FreedEdges;
    st.FreedEdges = edge;
}

/* remove any edges from the list which don't point to symbols */
void PruneNonSymEdges( symbol *sym )
{
    edgelist *list = static_cast<edgelist *>( sym->p.edges );
    edgelist *next;

    sym->p.edges = nullptr;
    for( ; list != nullptr; list = next ) {
        next = list->next;
        if( list->issym ) {
            list->next = static_cast<edgelist *>( sym->p.edges );
            sym->p.edges = list;
        } else {
            FreeEdge( list );
        }
    }
}

}  // namespace

void ResetObjStrip( void )
/************************/
{
    state().FreedEdges = nullptr;
}

void RefSeg( segdata * seg )
/*********************************/
/* mark a segment as being referenced, and chase through the segments that it
 * points to make sure they are also marked */
{
    edgelist *  edge;
    edgelist *  next;

    if( seg->isrefd
      || seg->visited )
        return;
//    if( !seg->iscode )
//        return;
    seg->isrefd = true;
    seg->visited = true;
    for( edge = static_cast<edgelist *>( seg->a.refs ); edge != nullptr; edge = next ) {
        DbgAssert( !edge->issym );
        next = edge->next;
        RefSeg( edge->u.seg );
        FreeEdge( edge );
    }
    seg->a.refs = nullptr;
    seg->visited = false;
}

bool MayBeLeftOut( const Link& link, const segdata * seg )
/********************************************************/
/* CodeBreaker: whether a segment is there only when something refers to it */
{
    return( link.OnlyComdats ? seg->iscdat && !seg->isidata : seg->iscode );
}

void AddSegEdge(Link& link,  segdata * seg, segdata * target )
/************************************************************/
/* CodeBreaker: reference from a segment to a segment */
{
    edgelist *  edge;

    if( seg == target || target->isrefd )
        return;
    if( seg->isrefd || !MayBeLeftOut( link, seg ) ) {
        RefSeg( target );
        return;
    }
    edge = AllocEdge(link);
    edge->u.seg = target;
    edge->issym = false;
    edge->next = static_cast<edgelist *>( seg->a.refs );
    seg->a.refs = edge;
}

void DataRef(Link& link,  symbol * sym )
/*********************************/
/* symbol referenced from data, so make sure it is included */
{
    if( (link.LinkState & LS_HAVE_PPC_CODE)
      && (link.FmtData.type & MK_PE) ) {
        std::string s = std::string( ".." ) + sym->name.u.ptr;

        sym = SymOp(link,  ST_FIND, s.c_str(), s.size() );
    }
    if( (sym->info & SYM_DEFINED)
      && !IS_SYM_IMPORTED( sym )
      && sym->p.seg != nullptr ) {      // (CodeBreaker: a number has no segment)
        RefSeg( sym->p.seg );
    }
    sym->info |= SYM_1_DCE_REF;
}

void AddEdge(Link& link,  segdata * seg, symbol * sym )
/************************************************/
/* reference from a segment to a symbol */
{
    edgelist *  edge;

    if( sym->info & SYM_DEFINED ) {
        if( !IS_SYM_IMPORTED( sym )
          && seg != sym->p.seg
          && sym->p.seg != nullptr ) {
            if( seg->isrefd
              || !MayBeLeftOut( link, seg ) ) {
                RefSeg( sym->p.seg );
            } else if( !sym->p.seg->isrefd ) {
                edge = AllocEdge(link);
                edge->u.seg = sym->p.seg;
                edge->issym = false;
                edge->next = static_cast<edgelist *>( seg->a.refs );
                seg->a.refs = edge;
            }
        }
    } else {    /* symbol is undefined */
        if( seg->isrefd
          || !MayBeLeftOut( link, seg ) ) {
            sym->info |= SYM_1_DCE_REF;
            PruneNonSymEdges( sym );
        } else {
            edge = AllocEdge(link);
            edge->u.seg = seg;
            edge->next = static_cast<edgelist *>( sym->p.edges );
            edge->issym = false;
            edge->reverse_dir = true;
            sym->p.edges = edge;
        }
    }
}

void AddSymEdge(Link& link,  symbol * srcsym, symbol * targsym )
/*********************************************************/
/* make a reference from one symbol to another */
{
    edgelist *  edge;

    if( srcsym->info & SYM_DEFINED ) {
        AddEdge(link,  srcsym->p.seg, targsym );
    } else {
        edge = AllocEdge(link);
        edge->u.sym = targsym;
        edge->issym = true;
        edge->next = static_cast<edgelist *>( srcsym->p.edges );
        srcsym->p.edges = edge;
    }
}

void AddSymSegEdge(Link& link,  symbol *srcsym, segdata *targsdata )
/******************************************************/
/* make a reference from symbol to segment */
{
    edgelist *  edge;

    if( IS_SYM_IMPORTED( srcsym ) ) {
        RefSeg( targsdata );
        return;
    }
    edge = AllocEdge(link);
    edge->u.seg = targsdata;
    edge->issym = false;
    if( srcsym->info & SYM_DEFINED ) {
        edge->next = static_cast<edgelist *>( targsdata->a.refs );
        targsdata->a.refs = edge;
    } else {
        edge->next = static_cast<edgelist *>( srcsym->p.edges );
        srcsym->p.edges = edge;
    }
}

void PassOnReferences(Link& link,  symbol * from, symbol * to )
/***************************************************************/
/* CodeBreaker: an undefined name turns out to be another one: whoever refers to it refers to that */
{
    edgelist *  edge = static_cast<edgelist *>( from->p.edges );
    edgelist *  next;

    from->p.edges = nullptr;
    if( from->info & SYM_1_DCE_REF ) {
        DataRef(link,  to );
    }
    for( ; edge != nullptr; edge = next ) {
        next = edge->next;
        if( edge->issym ) {
            AddSymEdge(link,  to, edge->u.sym );
        } else if( edge->reverse_dir ) {
            AddEdge(link,  edge->u.seg, to );
        } else {
            AddSymSegEdge(link,  to, edge->u.seg );
        }
        FreeEdge( edge );
    }
}

void DefStripSym(Link& link,  symbol * sym, segdata * seg )
/****************************************************/
/* Handle the effects of this symbol on the function call graph */
/* remember - the symbol contains a list of references to it's defining segment
 * so, if it's segment is ref'd, none of the references matter. if it is not,
 * and the referencing seg. is not, we have to put the edge on the ref'ing seg.
*/
{
    edgelist *  list;
    edgelist *  next;

    if( sym->info & SYM_1_DCE_REF ) {
        RefSeg( seg );
    }
    for( list = static_cast<edgelist *>( sym->p.edges ); list != nullptr; list = next ) {
        next = list->next;
        if( list->issym ) {
            DbgAssert(!list->reverse_dir); // for now this cannot happen
            AddEdge(link,  seg, list->u.sym );
            FreeEdge( list );
        } else {
            segdata *src, *trg;
            if( list->reverse_dir ) {
                src = list->u.seg;
                trg = seg;
            } else {
                src = seg;
                trg = list->u.seg;
            }
            if( trg->isrefd ) { /* seg is already refd, so don't need the edge*/
                FreeEdge( list );
            } else {
                if( src->isrefd ) {
                    RefSeg( trg );
                    FreeEdge( list );   /* no edge needed to ref'd seg. */
                } else {
                    list->reverse_dir = false;
                    list->u.seg = trg;  // make it point to this target.
                    list->next = static_cast<edgelist *>( src->a.refs );   // & add it to the ref list
                    src->a.refs = list;
                }
            }
        }
    }
    sym->p.seg = seg;
}

void DefStripImpSym( symbol * sym )
/****************************************/
/* Imported symbols can now reference just like normal symbols, except that
 (at the time of this writing) they don't have a segment like normal
 symbols. This is really the only reason why I did not want to use
 DefStripSym instead. If later on they gain segments, you might want
 to use DefStripSym instead. Note also that at the time of this writing,
 imported symbols are always included (which should probably be changed
 in the future).
*/
{
    edgelist *  list;
    edgelist *  next;

    for( list = static_cast<edgelist *>( sym->p.edges ); list != nullptr; list = next ) {
        next = list->next;
        if( !list->reverse_dir ) {
            if( list->issym ) {
                list->u.sym->info |= SYM_1_DCE_REF;
            } else {
                RefSeg(list->u.seg);
            }
        }
        FreeEdge( list );
    }
    sym->p.edges = nullptr;
}

void CleanStripInfo( symbol * sym )
/****************************************/
/* remove any stripping information from a symbol which does not need it */
{
    FreeEdgeList( static_cast<edgelist *>( sym->p.edges ) );
    sym->p.edges = nullptr;
}
