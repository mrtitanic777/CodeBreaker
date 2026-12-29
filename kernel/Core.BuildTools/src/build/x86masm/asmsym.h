/****************************************************************************
*
*                            Open Watcom Project
*
* Copyright (c) 2024-2025 The Open Watcom Contributors. All Rights Reserved.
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
* Description:  Assmebler symbols internal structures and definitions.
*
****************************************************************************/

#pragma once

#include "build/x86masm/base.h"
#include "build/x86masm/asminlin.h"

namespace cb_wasm {

enum memtype {
    MT_EMPTY,
    MT_BYTE,
    MT_WORD,
    MT_DWORD,
    MT_QWORD,
    MT_FWORD,
    MT_TBYTE,
    MT_OWORD,
    MT_SHORT,
    MT_NEAR,
    MT_FAR,
    MT_PTR,
    MT_SBYTE,
    MT_SWORD,
    MT_SDWORD,
    MT_STRUCT,
    MT_PROC,
    MT_ABS,
    MT_ERROR
};

enum lang_type {
    WASM_LANG_NONE,
    WASM_LANG_C,
    WASM_LANG_SYSCALL,
    WASM_LANG_STDCALL,
    WASM_LANG_PASCAL,
    WASM_LANG_FORTRAN,
    WASM_LANG_BASIC,
    WASM_LANG_WATCOM_C
};

typedef char        *(*mangle_func)( asm_sym_handle sym );

struct asm_sym {
    struct asm_sym  *next;
    char            *name;

    struct asm_sym  *segment;
    struct asm_sym  *structure;     /* structure type name */
    std::uint32_t         offset;
    std::uint32_t         first_size;     /* size of 1st initializer in bytes */
    std::uint32_t         first_length;   /* size of 1st initializer--elts. dup'd */
    std::uint32_t         total_size;     /* total number of bytes (sizeof) */
    std::uint32_t         total_length;   /* total number of elements (lengthof) */
    std::uint32_t         count;
    mangle_func     mangler;
    bool            is_public;
    bool            referenced;
    lang_type       langtype;
    memtype         mem_type;
    sym_state       state;
    asmfixup        *fixup;
};

asm_sym_handle   AsmLookup( const char *name );
asm_sym_handle   AsmGetSymbol( const char *name );
void             FreeASym( asm_sym_handle sym );

void             AsmTakeOut( const char *name );
void             AsmPurgeMacro( const char *name );
void             AsmRestorePurgedMacros();
void             AsmResetPassConstants();
bool             AsmChangeName( const char *old, const char *added );
void             AsmSetMandatoryName( asm_sym_handle sym, const char *name );
void             WriteListing();

asm_sym_handle   AllocDSym( const char * );

#define IS_SYM_COUNTER( x ) ( ( x[0] == '$' ) && ( x[1] == 0 ) )

}  // namespace cb_wasm
