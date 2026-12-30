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
* Description:  Routines for creating auto groups and packing segments
*
****************************************************************************/


#include <string.h>
#include <algorithm>
#include <map>
#include <string>
#include <utility>
#include <vector>
#include "build/x86link/link/linkstd.h"
#include "build/x86link/link/link.hpp"   /* CodeBreaker: the link's state */
#include "build/x86link/base/ring.h"
#include "pcobj.h"
#include "build/x86link/link/specials.h"
#include "build/x86link/layout/overlays.h"
#include "build/x86link/base/strtab.h"
#include "build/x86link/base/carve.h"
#include "build/x86link/link/permdata.h"
#include "build/x86link/layout/objcalc.h"
#include "build/x86link/objects/objnode.h"
#include "build/x86link/symbols/objpass1.h"
#include "build/x86link/symbols/symmem.h"

#include "build/x86link/link/run_state.hpp"
#include "clibext.h"



namespace {

struct AutoGrpState {
    group_entry     *curr_group = nullptr;
};

AutoGrpState &state()
{
    return cb_wlink::RunState::part<AutoGrpState>();
}

}  // namespace

static offset GetSegGroupPackLimit(Link& link,  seg_leader *seg )
/***************************************************/
// set packlimit if necessary.
{
    offset      limit;

    if( seg->info & SEGINF_CODE ) {
        if( link.LinkFlags & LF_PACKCODE_FLAG ) {
            return( link.PackCodeLimit );
        }
    } else {
        if( link.LinkFlags & LF_PACKDATA_FLAG ) {
            return( link.PackDataLimit );
        }
    }
    if( seg->info & SEGINF_USE_32 ) {
        limit = 0xFFFFFFFF;
    } else if( link.FmtData.type & MK_WIN_NE ) { /* windows doesn't like */
        limit = 0xFFF0;                     /* large code segments */
    } else {
        limit = 0xFFFF;
    }
    return( limit );
}

static seg_leader *GetNextSeg( section *sect, seg_leader *seg )
/*************************************************************/
/*
 * if seg == nullptr then get first segment in section
 * if seg != nullptr then get next segment after seg
 *
 * segments with debug info are skiped
 *
 * TODO!
 * now it goes through sorted class list
 * it can not handle DOSSEG segment order properly if class contains some segments
 * which are and are not member of DGROUP
 * it should be replaced by sorted segment list
 */
{
    class_entry *class_;

    if( seg == nullptr ) {
        for( class_ = sect->classes; class_ != nullptr; class_ = class_->next ) {
            if( (class_->flags & CLASS_DEBUG_INFO) == 0 ) {
                break;
            }
        }
        if( class_ == nullptr ) {
            return( nullptr );
        }
    } else {
        class_ = seg->class_;
    }
    while( (seg = static_cast<seg_leader *>( RingStep( class_->segs, seg ) )) == nullptr ) {
        for( class_ = class_->next; class_ != nullptr; class_ = class_->next ) {
            if( (class_->flags & CLASS_DEBUG_INFO) == 0 ) {
                break;
            }
        }
        if( class_ == nullptr ) {
            return( nullptr );
        }
    }
    return( seg );
}

static bool CanPack(Link& link,  seg_leader *seg1, seg_leader *seg2 )
/*******************************************************/
{
    if( link.FmtData.type & MK_WIN_VXD ) {
        // A VxD's LE objects are grouped BY CLASS, exactly as MS LINK does: the
        // DDK gives every locked segment (_LTEXT/_LDATA/_TEXT/_DATA/_BSS/CONST)
        // the class 'LCODE', so they merge into one locked object (obj1, holding
        // the code + DDB + service table), while INIT ('ICODE') and each pageable
        // message segment get their own class and stay separate. Retail VKD =
        // 10 objects that way. Packing UNRELATED flat segments (as the OS/2-flat
        // default does) collapsed VKD to 2 objects and diverged VMM's device-init;
        // never-packing over-split it to 11 (DDB/table in their own object). Pack
        // iff same class -> reproduces the retail per-class object layout.
        return( seg1->class_ == seg2->class_ && ( !link.LikeLink32 || seg1->group == seg2->group ) );   // (CodeBreaker: there each section is a group already)
    }
    if( seg1->info & SEGINF_CODE ) {
        if( seg2->combine == COMBINE_INVALID ) {
            return( false );
        }
    } else {
        if( seg1->align != seg2->align ) {
            return( false );
        }
    }
    if( (seg1->info & (SEGINF_USE_32 | SEGINF_CODE)) != (seg2->info & (SEGINF_USE_32 | SEGINF_CODE)) )
        return( false );
    if( seg1->segflags != seg2->segflags
      || (seg2->info & SEGINF_FIXED) )
        return( false );
    if( seg1->class_ != seg2->class_
      && (seg2->class_->flags & CLASS_FIXED) )
        return( false );
    if( seg1->group != seg2->group )
        return( false );
    return( true );
}

static group_entry *GetAutoGroup(Link& link,  bool abs_seg )
/***********************************************/
{
    group_entry      *group;
    group_entry **   grp_list;

    if( abs_seg ) {
        grp_list = &link.AbsGroups;
    } else {
        grp_list = &link.Groups;
    }
    group = AllocGroup(link,  AutoGrpName, grp_list );
    if( !abs_seg ) {
        state().curr_group = group;
    }
    return( group );
}

static void PackSegs(Link& link,  seg_leader *seg, unsigned num_segs )
/********************************************************/
{
    group_entry         *group;

    if( num_segs == 0 )
        return;

    if( seg->group != nullptr ) {
        group = seg->group;
    } else {
        group = GetAutoGroup(link,  seg->info & SEGINF_ABSOLUTE );
    }
    group->section = seg->class_->section;
    while( num_segs != 0 ) {
        if( seg->group == nullptr
          || seg->group == group ) {
            if( (seg->info & SEGINF_CODE) == 0 ) {
                group->segflags |= SEG_DATA;
            }
            if( (seg->class_->flags & CLASS_READ_ONLY) == 0 ) {
                group->segflags &= ~SEG_READ_ONLY;
            }
            if( seg->class_->flags & CLASS_COPY ) {  // If class is copied, mark group accordingly
                group->isdup = true;
            }
            if( seg->group == nullptr ) {              // if its not in a group add it to this one
                seg->group = group;
                Ring2Append( &group->leaders, seg );
            }
            --num_segs;
        }
        seg = GetNextSeg( group->section, seg );
    }
}

static void AutoGroupSect(Link& link,  section *sect )
/****************************************/
{
    seg_leader      *seg;
    seg_leader      *packstart;
    offset          size;
    offset          new_size;
    offset          align_size;
    unsigned        num_segs;
    bool            lastseg = false;    // true iff this should be last seg in group.
    offset          limit = 0;

    link.CurrentSeg = nullptr;
    size = 0;
    num_segs = 0;
    packstart = nullptr;
    for( seg = nullptr; (seg = GetNextSeg( sect, seg )) != nullptr; ) {
        if( seg->info & SEGINF_ABSOLUTE ) {
            PackSegs(link,  seg, 1 );
        } else {
            if( packstart == nullptr ) {
                limit = GetSegGroupPackLimit(link,  seg );
                packstart = seg;
            }
            align_size = CAlign(link,  size, seg->align );
            new_size = align_size + seg->size;
            if( ( new_size >= limit )      // group overflow 16/32-bit
              || ( new_size < size )     // group overflow 32-bit
              || lastseg
              || !CanPack(link,  packstart, seg ) ) {
                PackSegs(link,  packstart, num_segs );
                packstart = seg;
                num_segs = 1;
                if( link.FmtData.type & MK_REAL_MODE ) {
                    size = ( align_size & 0xF ) + seg->size;
                } else {
                    size = seg->size;
                }
                lastseg = false;
                limit = GetSegGroupPackLimit(link,  seg );
            } else {
                size = new_size;
                ++num_segs;
            }
            if( seg->info & SEGINF_LAST_SEGMENT ) {
                lastseg = true;
            }
        }
    }
    PackSegs(link,  packstart, num_segs );
}

static void InitGroup( group_entry *group )
/*****************************************/
{
    SET_ADDR_UNDEFINED( group->addr );
    group->totalsize = 0;
    group->size = 0;
    group->segflags = DEFAULT_GRP_FLAGS;
    group->u.os2flags = 0;
    group->isfree = false;
    group->isautogrp = false;
    group->isdup = false;
    group->g.reloclist = nullptr;
}

group_entry *AllocGroup(Link& link,  const char *name, group_entry **grp_list )
/*****************************************************************/
{
    group_entry *group;
    symbol      *sym;

    group = static_cast<group_entry *>( CarveAlloc(link,  link.CarveGroup ) );
    group->leaders = nullptr;
    sym = static_cast<symbol *>( PermAlloc( link, sizeof( *sym ) ) ); // second class slave citizen
    BasicInitSym( sym );
    sym->namelen_cmp = strlen( name );
    sym->name.u.ptr = AddBufferStringTable(link,  &link.PermStrings, name, sym->namelen_cmp + 1 );
    SET_SYM_TYPE( sym, SYM_GROUP );
    sym->info |= SYM_STATIC;
    group->next = nullptr;
    InitGroup( group );
    group->sym = sym;
    AppendList( reinterpret_cast<void **>( grp_list ), group );
    if( stricmp( name, DataGrpName ) == 0 ) {
        link.DataGroup = group;
    } else if( name == AutoGrpName ) {
        group->isautogrp = true;
    }
    return( group );
}

static void SortGroup(Link& link,  seg_leader *seg )
/**************************************/
// Go through the classes & segments, and rebuild the group list in sorted form
{
    if( seg->group == nullptr )
        return;
    if( seg->info & SEGINF_ABSOLUTE )
        return;
    Ring2Append( &seg->group->leaders, seg );
    if( seg->group->next == nullptr ) { // not in the list yet
        group_entry *&curr = state().curr_group;
        if( curr == nullptr ) {
            link.Groups = curr = seg->group;
        } else {
            curr->next = seg->group;
            curr = curr->next;
        }
        // Make the list circular so we have an easy way of telling if a node
        // is in the list.
        curr->next = link.Groups;
        link.NumGroups--;
        DbgAssert( link.NumGroups >= 0 );
    }
}

static void SortGroupList(Link& link)
/*******************************/
// Sort the group list by segments within classes.
{
    group_entry     *group;
    unsigned        number;

    link.NumGroups = 0;
    if( link.Groups == nullptr )
        return;

    // first, set all of the links in the group list to nullptr
    while( (group = link.Groups) != nullptr ) {
        link.Groups = link.Groups->next;  // Take group out of original ring
        group->next = nullptr;
        group->leaders = nullptr;
        link.NumGroups++;
    }
    number = link.NumGroups;
    state().curr_group = nullptr;
    WalkLeaders(link,  bind_link( link, SortGroup ) );
    state().curr_group->next = nullptr;  // break the circular list.
    link.NumGroups = number;            // save # of groups.
}

#ifdef _EXE
static bool CheckGroupSplit( void *leader, void *sect )
/*****************************************************/
{
    return( static_cast<seg_leader *>( leader )->class_->section != static_cast<section *>( sect ) );
}

static void FindSplitGroups(Link& link)
/*********************************/
// a group can be split by accidentally putting parts of it into different
// overlays. This causes all hell to break loose, so this checks to make sure
// that this doesn't happen.
{
    group_entry     *group;

    if( link.FmtData.type & MK_OVERLAYS ) {
        for( group = link.Groups; group != nullptr; group = group->next ) {
            if( Ring2Lookup( group->leaders, CheckGroupSplit, group->section ) ) {
                LnkMsg(link,  ERR+MSG_OVL_GROUP_SPLIT, "s", group->sym->name );
            }
        }
    }
}
#endif

static void NumberNonAutos(Link& link)
/********************************/
{
    group_entry         *group;
    unsigned            num;

    num = 0;
    for( group = link.Groups; group != nullptr; group = group->next ) {
        if( group->isautogrp ) {
            group->num = 0;
        } else {
            num++;
            group->num = num;
        }
    }
}

static void OrderAsLink32(Link& link, const std::vector<group_entry *> &met)
/**************************************************************************
 * CodeBreaker, OPTION LIKELINK32: code, .bss, .rdata, .data, .idata and the others, each kind in the order the objects brought them
 */
{
    const auto place = [&](const group_entry *group) {
        if( (group->segflags & SEG_DATA) == 0 ) {
            return( 0 );
        }
        if( strcmp( group->sym->name.u.ptr, ".bss" ) == 0 ) {
            return( 1 );
        }
        if( strcmp( group->sym->name.u.ptr, CoffRdataSegName ) == 0 ) {
            return( 2 );
        }
        return( group == link.DataGroup ? 3 : group == link.IDataGroup ? 4 : 5 );
    };
    const auto goes = [&](const group_entry *group) {       // (what a device throws away when it has begun is at its end)
        return( (link.FmtData.type & MK_WIN_VXD) && group->leaders != nullptr && (group->leaders->segflags & SEG_DISCARD) ? 6 : place( group ) );
    };
    std::vector<group_entry *> all;

    for( group_entry *group = link.Groups; group != nullptr; group = group->next ) {
        all.push_back( group );
    }
    std::ranges::stable_sort( all, {}, [&](group_entry *group) { return( std::pair( goes( group ), std::ranges::find( met, group ) - met.begin() ) ); } );
    group_entry **next = &link.Groups;
    for( group_entry *group : all ) {
        *next = group;
        next = &group->next;
    }
    *next = nullptr;
}

static std::string SectionOf(Link& link, const group_entry *group)
{
    const char *const name = group->sym->name.u.ptr;
    return( group == link.DataGroup ? ".data" : strcmp( name, AutoGrpName ) == 0 ? ".text" : name );
}

static void MergeSections(Link& link)
/************************************
 * CodeBreaker, OPTION MERGESECTION: what is in one section becomes part of another, which keeps its access; one that is not there yet is
 * the first of those that go into it, with another name
 */
{
    std::map<std::string, group_entry *>    sections;
    std::vector<group_entry *>              all;

    for( group_entry *group = link.Groups; group != nullptr; group = group->next ) {
        all.push_back( group );
        sections.try_emplace( SectionOf(link, group ), group );
    }
    std::ranges::stable_partition( all, [](const group_entry *group) { return( (group->segflags & SEG_DATA) == 0 ); } );   // (code goes first)
    for( group_entry *&group : all ) {
        const std::string from = SectionOf(link, group );
        std::string into = from;
        // (one may be merged into another that is merged itself, but not for ever)
        for( std::size_t steps = link.SectionsMerged.size(); steps != 0; --steps ) {
            const auto said = link.SectionsMerged.find( into );
            if( said == link.SectionsMerged.end() ) {
                break;
            }
            into = said->second;
        }
        if( into == from ) {
            continue;
        }
        if( group == link.DataGroup ) {
            link.DataGroup = nullptr;
        }
        if( const auto [there, is_new] = sections.try_emplace( into, group ); is_new ) {
            group->sym->name.u.ptr = AddBufferStringTable(link,  &link.PermStrings, into.c_str(), into.size() + 1 );
            group->sym->namelen_cmp = into.size();
            group->isautogrp = false;
        } else {
            group_entry *const target = there->second;
            WalkLeaders(link,  [&](seg_leader *seg) {
                if( seg->group == group ) {
                    seg->group = target;
                    seg->segflags = target->leaders->segflags;
                }
            } );
            group = nullptr;
        }
    }
    group_entry **next = &link.Groups;
    for( group_entry *group : all ) {
        if( group != nullptr ) {
            *next = group;
            next = &group->next;
        }
    }
    *next = nullptr;
}

void AutoGroup(Link& link)
/********************/
{
    WalkAllSects(link,  bind_link( link, AutoGroupSect ) );
    if( !link.SectionsMerged.empty() ) {
        MergeSections(link);
    }
    std::vector<group_entry *> met;
    for( group_entry *group = link.Groups; group != nullptr; group = group->next ) {
        met.push_back( group );
    }
    SortGroupList(link);
    if( link.LikeLink32 ) {
        OrderAsLink32(link, met);
    }
#ifdef _EXE
    FindSplitGroups(link);
#endif
    // (CodeBreaker: resources alone are enough for a DLL of Windows NT)
    if( link.NumGroups == 0 && ( (link.FmtData.type & MK_PE) == 0 || link.FmtData.resource == nullptr ) ) {
        LnkMsg(link,  FTL+MSG_NO_CODE_OR_DATA, nullptr );
    }
    NumberNonAutos(link);
}
