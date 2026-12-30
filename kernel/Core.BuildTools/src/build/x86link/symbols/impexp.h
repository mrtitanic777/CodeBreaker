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
* Description:  Declarations related to exports and imports.
*
****************************************************************************/

#pragma once   /* CodeBreaker: each header once (the directive layer includes them as C++ headers) */


#include <vector>
#include <string>

typedef struct entry_export {
    struct entry_export *next;
    name_strtab         name;
    ordinal_t           ordinal;
    unsigned_16         iopl_words;
    boolbit             isresident  : 1;
    boolbit             isexported  : 1;
    boolbit             ismovable   : 1;
    boolbit             isanonymous : 1;
    boolbit             isfree      : 1;
    boolbit             isprivate   : 1;
    boolbit             isiopl      : 1;
    boolbit             isnodata    : 1;    /* CodeBreaker: NODATA, the caller's data segment (no shared-data flag) */
    boolbit             isdata      : 1;    /* CodeBreaker: DATA and CONSTANT of a definition file, for the list of exports */
    boolbit             isconstant  : 1;
    boolbit             ispassedon  : 1;    /* CodeBreaker: `impname` is the function of another DLL that stands behind it: OTHER.name */
    unsigned            made;               /* CodeBreaker: how many were made before it */
    symbol              *sym;
    char                *impname;
    addr_type           addr;
} entry_export;

extern ordinal_t        FindEntryOrdinal(Link& link,  addr_type, group_entry * );
extern void             FreeExportList(Link& link);
extern void             AddToExportList(Link& link,  entry_export * );
extern void             MatchExports(Link& link);
extern std::string      ImportedName( const entry_export * );
extern std::vector<entry_export *> ExportsAsLink(Link& link);
extern void             MSExportKeyword(Link& link,  const length_name *, const length_name *, unsigned, ordinal_t );
extern void             MSImportAddress(Link& link,  symbol *, const length_name *, const length_name *, ordinal_t );
extern void             MSImportKeyword(Link& link,  symbol *, const length_name *, const length_name *, ordinal_t );
extern dll_sym_info     *AllocDLLInfo(Link& link);
extern void             FreeImport(Link& link,  dll_sym_info * );
extern entry_export     *AllocExport(Link& link,  const char *, size_t );
extern bool             IsSymElfImported( symbol * );
extern bool             IsSymElfExported(Link& link,  symbol * );
extern bool             IsSymElfImpExp(Link& link,  symbol * );
extern void             KillDependantSyms(Link& link,  symbol * );
extern void             CheckExport(Link& link,  const char *, ordinal_t, bool );
