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
* Description:  WHEN YOU FIGURE OUT WHAT THIS FILE DOES, PLEASE
*               DESCRIBE IT HERE!
*
****************************************************************************/

#pragma once

#include "build/x86masm/base.h"
#include "build/x86masm/omfrec.h"

namespace cb_wasm {

void FixInit();
void FixFini();
/*
    FixInit must be called before any other routines in this modules.
    FixFini free's any memory used by this module, along with all the
    outstanding fixups.
*/

fixuprec *FixNew();
/*
    Allocate memory for a new fixup.
*/

fixuprec *FixDup( const fixuprec *fix );
/*
    Allocate a new fixup, and copy fix into it.
*/

void FixKill( fixuprec *fix );
/*
    Free the memory used by fix.
*/

/********** the following are used for parsing fixups *************/

fixinfo *FixBegin();
/*
    Begin parsing fixups.  The structure returned contains state
    information to deal with threads.
*/

fixuprec *FixGetFix( fixinfo *info, obj_rec_handle objr );
/*
    Read a fixup.
*/

void FixGetLRef( fixinfo *info, obj_rec_handle objr, logref *log );
/*
    Read a logical reference.
*/

void FixGetPRef( fixinfo *info, obj_rec_handle objr, physref *phys );
/*
    Read a physical reference.
*/

void FixGetRef( fixinfo *info, obj_rec_handle objr, logphys *lp, int is_logical );
/*
    Read a logical or a physical reference depending on is_logical.
*/

void FixEnd( fixinfo *info );
/*
    Called to free the memory allocated by FixBegin.
*/

/********** the following are used for generating fixups *************/

std::uint16_t FixGenFix( fixuprec *fix, std::uint8_t *buf, int type );
/*
    Create the binary representation of fix, for the OMF described by
    fixgen_type type, into buf.  Returns the number of bytes written.
    buf must be at least FIX_GEN_MAX bytes large.
*/

std::uint16_t FixGenLRef( logref *log, std::uint8_t *buf, int type );
std::uint16_t FixGenPRef( physref *phys, std::uint8_t *buf, int type );
std::uint16_t FixGenRef( logphys *lp, int is_logical, std::uint8_t *buf, int type );
/*
    Generate references.  See FixGenFix comment for details.
*/

}  // namespace cb_wasm
