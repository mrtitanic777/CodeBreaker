/****************************************************************************
*
*                            Open Watcom Project
*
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


extern void     RefSeg( segdata * );
extern bool     MayBeLeftOut( const Link& link, const segdata * );
extern void     AddSegEdge(Link& link,  segdata *, segdata * );
extern void     PassOnReferences(Link& link,  symbol *, symbol * );
extern void     DataRef(Link& link,  symbol * );
extern void     AddEdge(Link& link,  segdata *, symbol * );
extern void     AddSymEdge(Link& link,  symbol *, symbol * );
extern void     AddSymSegEdge(Link& link,  symbol *srcsym, segdata *tarsgdata );
extern void     DefStripSym(Link& link,  symbol *, segdata * );
extern void     DefStripImpSym( symbol * sym );
extern void     CleanStripInfo( symbol * );
extern void     RefGroupSegs( group_entry * );
extern void     ResetObjStrip( void );
