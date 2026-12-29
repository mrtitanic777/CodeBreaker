/****************************************************************************
*
*                            Open Watcom Project
*
* Copyright (c) 2025      The Open Watcom Contributors. All Rights Reserved.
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

#pragma once   /* CodeBreaker: each header once (the directive layer includes them as C++ headers) */

#include <string_view>



extern void         DBIInit(Link& link);
extern void         DBISectInit(Link& link,  section * );
extern void         DBIInitModule(Link& link,  mod_entry * );
extern void         DBIP1Source(Link& link,  const byte *, const byte * );
extern section      *DBIGetSect(Link& link,  const char * );
extern void         DBIColClass( class_entry * );
extern unsigned_16  DBIColSeg(Link& link,  class_entry * );
extern void         DBIP1ModuleScanned(Link& link);
extern bool         DBISkip(Link& link,  seg_leader * );
extern bool         DBINoReloc( seg_leader * );
extern void         DBIPreAddrCalc(Link& link);
extern void         DBIComment( void );
extern void         DBIAddModule(Link& link,  mod_entry *, section * );
extern void         DBIGenModule(Link& link);
extern void         DBIDefClass(Link& link,  class_entry *, unsigned_32 );
extern void         DBIAddLocal(Link& link,  seg_leader *, offset );
extern void         DBIAddGlobal(Link& link,  symbol * );
extern void         DBIGenGlobal(Link& link,  symbol *, section * );
extern void         DBIAddLines(Link& link,  segdata *, const void *, size_t, bool );
extern void         SetSourceName(Link& link, std::string_view name);
extern void         DBIAddrStart(Link& link);
extern void         DBIAddrSectStart(Link& link,  section * );
extern void         DBIP2Start(Link& link,  section * );
extern void         DBIFini(Link& link,  section * );
extern void         DBISectCleanup(Link& link,  section * );
extern void         DBICleanup(Link& link);
extern void         DBIWrite(Link& link);
extern void         ResetDBI(Link& link);
