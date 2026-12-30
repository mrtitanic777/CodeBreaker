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
* Description:  Declaration for OBJ output queues
*
****************************************************************************/

#pragma once

#include "build/x86masm/base.h"

namespace cb_wasm {

struct line_num_info {
    unsigned_16 number;
    unsigned_32 offset;
    const FNAME *srcfile;
};

void     AddPublicData( dir_node_handle data );
void     AddPublicProc( dir_node_handle data );
void     AddLnameData( dir_node_handle data );
void     AddAliasData( char *data );
void     AddLinnumData( line_num_info *data );

bool     GetLnameData( obj_rec_handle );
char     *GetAliasData( bool );
bool     GetPublicData();
int      GetLinnumData( int limit, linnum_data **ldata, bool *need32 );

void     FreeAllQueues();

const    char *NameGet( std::uint16_t hdl );

}  // namespace cb_wasm
