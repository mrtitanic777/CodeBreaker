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
* Description:  OMF record definitions.
*
****************************************************************************/

#pragma once

#include "build/x86masm/base.h"
#include "build/x86masm/shared.h"

namespace cb_wasm {

struct physref {
    std::uint16_t frame;          /* frame number of physical reference       */
    std::uint32_t offset;         /* offset into reference                    */
};

struct logref {
    std::uint8_t  frame       :3; /* F_ types from pcobj.h                    */
    std::uint8_t  target      :3; /* T_ types from pcobj.h (only T0-T3)       */
    std::uint8_t  is_secondary:1; /* can write target in a secondary manner   */

    std::uint16_t frame_datum;    /* datum for different frame methods        */
    std::uint16_t target_datum;   /* datum for different target methods       */
    std::int32_t  target_offset;  /* offset of target for target method       */
};

union logphys {
    logref  log;
    physref phys;
};

struct coment_info {
    std::uint8_t  attr;           /* attribute field from coment record       */
    std::uint8_t  token_class;          /* class field from coment record           */
};
/*
    A COMENT record is created by filling in the above fields, and attaching
    any appropriate data with the Obj...() functions below.
*/

struct modend_info {
    std::uint8_t  main_module :1; /* module is a main module                  */
    std::uint8_t  start_addrs :1; /* module has start address                 */
    std::uint8_t  is_logical  :1; /* is logical or physical reference         */
    logphys ref;            /* a logical or physical reference          */
};
/*
    A MODEND is described completely by the above information; no data
    should be attached to a MODEND.
*/

struct lnames_info {
    std::uint16_t first_idx;      /* index of first name in this record       */
    std::uint16_t num_names;      /* number of names in this record           */
};
/*
    LNAMES, EXTDEFs, and COMDEFs all use this structure.  The actual
    LNAMES/etc are in the data attached to the record.
*/

struct grpdef_info {
    std::uint16_t idx;            /* index of this grpdef record              */
};
/*
    The data that defines the GRPDEF should be attached to this record.
*/

enum segdef_align_values {
    SEGDEF_ALIGN_ABS        = 0,/* absolute segment - no alignment          */
    SEGDEF_ALIGN_BYTE       = 1,/* relocatable seg  - byte aligned          */
    SEGDEF_ALIGN_WORD       = 2,/*                  - word aligned          */
    SEGDEF_ALIGN_PARA       = 3,/*                  - para aligned          */
    SEGDEF_ALIGN_PAGE       = 4,/*                  - page aligned          */
    SEGDEF_ALIGN_DWORD      = 5,/*                  - dword aligned         */
    SEGDEF_ALIGN_4KPAGE     = 6 /*                  - 4k page aligned       */
    /* if more than 16 types then adjust bitfield width in segdef_info */
};

struct segdef_info {
    std::uint16_t idx;            /* index for this segment                   */
    std::uint8_t  align       :4; /* align field (enum segdef_align_values)   */
    std::uint8_t  combine     :4; /* combine field (values in pcobj.h)        */
    std::uint8_t  use_32      :1; /* use_32 for this segment                  */
    std::uint8_t  access_valid:1; /* does next field have valid value         */
    std::uint8_t  access_attr :2; /* easy omf access attributes (see pcobj.h) */
    physref abs;            /* (conditional) absolute physical reference*/
    std::uint32_t seg_length;     /* length of this segment                   */
    std::uint16_t seg_name_idx;   /* name index of this segment               */
    std::uint16_t class_name_idx; /* class name index of this segment         */
    std::uint16_t ovl_name_idx;   /* overlay name index of this segment       */
};
/*
    All data necessary for a SEGDEF is defined in the above structure.  No
    data should be attached to the record.
*/

struct ledata_info {
    std::uint16_t     idx;        /* index of segment the data belongs to     */
    std::uint32_t     offset;     /* offset into segment of start of data     */
};
/*
    LEDATAs and LIDATAs both use this structure.  The data that comprises the
    record should be attached.
*/

struct base_info {
    std::uint16_t grp_idx;        /* index of the group base                  */
    std::uint16_t seg_idx;        /* index of the segment                     */
    std::uint16_t frame;          /* valid if grp_idx == 0 && seg_idx == 0    */
};                /* appears at beginning of appropriate recs */
/*
    This appears at the beginning of LINNUMs and PUBDEFs.  (see the
    appropriate structures.
*/

struct comdat_info {
    base_info   base;
    std::uint8_t      flags;
    std::uint8_t      attributes;
    std::uint8_t      align;
    std::uint32_t     offset;
    std::uint16_t     type_idx;
    std::uint16_t     public_name_idx;
};

/*
    The ordering of this enumerated type is depended on in several places.
*/
enum {                      /* method of fixing up location:            */
    FIX_LO_BYTE,            /* relocate lo byte of offset               */
    FIX_OFFSET,             /* relocate offset (2 bytes)                */
    FIX_BASE,               /* relocate base (2 bytes)                  */
    FIX_POINTER,            /* relocate pointer (base:offset 4 bytes)   */
    FIX_HI_BYTE,            /* relocate hi byte of offset               */
    FIX_OFFSET386,          /* relocate offset (4 bytes)                */
    FIX_POINTER386,         /* relocate pointer (base:offset 6 bytes)   */
    /* don't define more than 8 values without changing bit field */
};

struct fixuprec {
    struct fixuprec *next;          /* useful for placing in linked list        */
    std::uint8_t          loc_method      :3;
    std::uint8_t          self_relative   :1; /* self or seg relative                 */
    std::uint8_t          loader_resolved :1; /* loader resolved relocation           */
    std::uint32_t         loc_offset;     /* see note below                           */
    logref          lr;             /* logical reference data                   */
};

/*
    fixuprec.loc_offset has two purposes:  when the fixuprec is built by FixGetFix,
    this field will contain the value of the "data_rec_offset" 10-bit offset
    into the previous LE/LIDATA.  When the fixuprec is written, this field must
    contain a similar value (10-bit number which is offset from beginning of
    most recent LE/LIDATA).  However, it is a full 32-bit wide field to allow
    other routines room to play.  i.e., in the WATCOM parser uses the 32-bit
    field as a full offset into the debugging information segments ($$TYPES or
    $$SYMBOLS); this is handled by WAT2CAN0.C.
*/

struct fixinfo {
    /* caller should not touch these fields */
    struct {
        std::uint8_t  method;
        std::uint16_t datum;
    } trd[ 8 ];
};

enum fixgen_types {
    FIX_GEN_INTEL,
    FIX_GEN_MS386
};
#define FIX_GEN_MAX     11          /* max number of bytes FixGenFix requires */

/*
 * forward declaration
 */
struct obj_rec;
using obj_rec_handle = obj_rec*;

struct fixup_info {
    obj_rec_handle  data_rec;   /* ptr to the data record this belongs to   */
    fixuprec        *fixup;     /* linked list of processed fixups          */
};
/*
    No data should be attached to these records; all information is in
    the linked list of fixup records.
*/

struct linnum_data {
    std::uint16_t number;         /* line number in source file               */
    std::uint32_t offset;         /* offset into segment                      */
};

struct linnum_info {
    base_info       base;       /* base information                         */
    std::uint16_t         num_lines;  /* number of elements in following array    */
    linnum_data     *lines;     /* array of size num_lines                  */
};

struct linsym_info {
    std::uint8_t          flags;      /* for LINSYM records                       */
    std::uint16_t         public_name_idx; /* for LINSYM records                  */
    std::uint16_t         num_lines;  /* number of elements in following array    */
    linnum_data     *lines;     /* array of size num_lines                  */
};
/*
    No data should be attached to these records.  All necessary information
    is in the lines array.
*/
typedef std::uint16_t     name_handle;

struct pubdef_data {
    name_handle name;           /* name of this public                      */
    std::uint32_t     offset;         /* public offset                            */
    union {                     /* see PUBDEF.h for more information        */
        std::uint16_t     idx;        /* Intel OMF type index                     */
    } type;
};

struct pubdef_info {
    base_info   base;           /* base information                         */
    std::uint16_t     num_pubs;       /* number of publics in following array     */
    pubdef_data *pubs;          /* array of size num_pubs                   */
    std::uint8_t      free_pubs : 1;  /* can we MemFree the pubs array?           */
    std::uint8_t      processed : 1;  /* for use by dbg_generator (init'd to 0)   */
};
/*
 * (This format for PUBDEFs is probably only useful for OMF output.)
 * No data should be attached to this record.
 * Everything is described by the pubs array.
 */

union objrec_info {
    coment_info  coment;
    modend_info  modend;
    lnames_info  lnames;
    lnames_info  llnames;
    lnames_info  extdef;
    lnames_info  comdef;
    lnames_info  cextdef;
    grpdef_info  grpdef;
    segdef_info  segdef;
    ledata_info  ledata;
    ledata_info  lidata;
    base_info    base;
    fixup_info   fixupp;
    linnum_info  linnum;
    linsym_info  linsym;
    pubdef_info  pubdef;
    comdat_info  comdat;
};

struct obj_rec {
    struct obj_rec  *next;
    std::uint16_t         length;     /* the length field for this record  (PRIVATE)  */
    std::uint16_t         curoff;     /* offset of next read within record (PRIVATE)  */
    std::uint8_t          *data;      /* data for this record              (PRIVATE)  */
    std::uint8_t          command;    /* the command field for this record            */
    std::uint8_t          is_32   : 1;/* is this a Microsoft 32bit record             */
    std::uint8_t          free_data:1;/* should we MemFree( data )??       (PRIVATE)  */
    objrec_info     u;          /* data depending on record type                */
};

struct lifix {
    struct lifix    *next;
    std::uint16_t         lower_bound;
    std::int16_t          delta;
};

struct lifix_list {
    lifix   *head;
};

}  // namespace cb_wasm
