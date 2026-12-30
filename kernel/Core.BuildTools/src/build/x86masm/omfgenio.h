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
* Description:  WHEN YOU FIGURE OUT WHAT THIS FILE DOES, PLEASE
*               DESCRIBE IT HERE!
*
****************************************************************************/

#pragma once

#include "build/x86masm/base.h"
#include "build/x86masm/omfrec.h"

namespace cb_wasm {

std::uint16_t      get16le( std::uint8_t *p );
std::uint32_t      get32le( std::uint8_t *p );
std::uint8_t *put16le( std::uint8_t *p, std::uint16_t word );
std::uint8_t *put32le( std::uint8_t *p, std::uint32_t dword );
void         ObjWriteOpen();
void         ObjWriteClose( bool del );
void         ObjWBegRec( std::uint8_t command );
void         ObjWEndRec();
void         ObjWrite8( std::uint8_t byte );
void         ObjWrite16( std::uint16_t word );
void         ObjWrite32( std::uint32_t dword );
void         ObjWriteIndex( std::uint16_t index );
void         ObjWrite( const std::uint8_t *buffer, std::uint16_t len );
void         ObjWriteRec( std::uint8_t command, std::uint16_t length, const std::uint8_t *contents );

}  // namespace cb_wasm
