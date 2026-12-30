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
* Description:  directives declarations
*
****************************************************************************/

#pragma once

#include "build/x86masm/base.h"
#include "build/x86masm/omfobjre.h"

namespace cb_wasm {

#define MAX_LNAME       255
#define LNAME_NULL      0

typedef std::uint16_t direct_idx; // directive index, such as segment index,
                            //group index or lname index, etc. follow OMF output

/* Paul Edwards
   Note that there is code that is dependent on the ordering
   of these model types. */
enum mod_type {
    MOD_NONE    = 0,
    MOD_TINY    = 1,
    MOD_SMALL   = 2,
    MOD_COMPACT = 3,
    MOD_MEDIUM  = 4,
    MOD_LARGE   = 5,
    MOD_HUGE    = 6,
    MOD_FLAT    = 7,
};             // Memory model type

enum dist_type {
    STACK_NONE,
    STACK_NEAR,
    STACK_FAR,
};            // Stack distance
#define NUM_STACKTYPE 3

enum vis_type {
    VIS_PRIVATE,
    VIS_PUBLIC,
    VIS_EXPORT,
};             // Type of visibility for procedure

enum os_type {
    OPSYS_DOS,
    OPSYS_OS2
};              // Type of operating system
#define NUM_OS 2

enum table_type {
    TAB_NONE = -1,
    TAB_SEG,            // order seg, grp, lname is important
    TAB_GRP,
    TAB_EXT,
    TAB_CONST,
    TAB_PROC,
    TAB_MACRO,
    TAB_STRUCT,
    /*
     * following tables are not part of assembler name space
     */
    TAB_CLASS_LNAME,
    TAB_LIB,
    TAB_FPPATCH,
    TAB_SIZE,
};

#define TAB_SYMSPACE_SIZE   TAB_CLASS_LNAME

enum {
    QUERY_COMMENT,
    QUERY_COMMENT_DELIM,
    START_COMMENT,
    END_COMMENT
};                      // parms to Comment

enum irp_type {
    IRP_CHAR,
    IRP_WORD,
    IRP_REPEAT
};

enum seg_type {
    SEGTYPE_UNDEF = -1,
    SEGTYPE_ISDATA,
    SEGTYPE_ISCODE
};

/*
 * forward declaration
 */
//typedef struct dir_node dir_node;

/*---------------------------------------------------------------------------*/

struct stacknode {
    stacknode   *next;
    void        *elt;
};

/*---------------------------------------------------------------------------*/
/* Structures for grpdef, segdef, externdef, pubdef, included library,       */
/* procedure and symbolic integer constants.                                 */
/*---------------------------------------------------------------------------*/

struct seg_list {
    struct seg_list     *next;
    dir_node_handle     seg;
    unsigned            nesting;    // count of extra (nested) reopens of this same segment
};

struct grp_info {
    direct_idx          idx;            // group lname/order index
    seg_list            *seglist;       // list of segments in the group
    direct_idx          numseg;         // number of segments in the group
};

struct seg_info {
    direct_idx          idx;            // segment lname/order index
    asm_sym_handle      group;          // its group
    std::uint32_t             start_loc;      // starting offset of current ledata or lidata
    std::uint8_t              align       :4; // align field (enum segdef_align_values)
    std::uint8_t              combine     :4; // combine field (values in pcobj.h)
    boolbit             readonly    :1; // if the segment is readonly
    boolbit             ignore      :1; // ignore this if the seg is redefined
    boolbit             use32       :1; // 32-bit segment
    seg_type            iscode;         // segment is belonging to "CODE" or 'DATA' class
    std::uint32_t             current_loc;    // current offset in current ledata or lidata
    std::uint32_t             length;         // segment length
    std::uint16_t             abs_frame;      // frame for absolute segment
    asm_sym_handle      class_name;     // segment class name (lname)
};

struct ext_info {
    direct_idx          idx;            // external definition index
    boolbit             use32       :1;
    boolbit             comm        :1;
    boolbit             global      :1;
    std::uint32_t       comm_size;
    uint                comm_distance;
};

struct const_info {
    asm_tok             *tokens;        // array of asm_tok's to replace symbol
    token_idx           count;          // number of tokens
    boolbit             predef      :1; // whether it is predefined symbol
    boolbit             redefine    :1; // whether it is redefinable or not
    boolbit             expand_early:1; // if true expand before parsing
    boolbit             main_file   :1; // defined in the top-level source (not an include)
};

struct regs_list {
    struct regs_list    *next;
    char                *reg;
};

struct label_list {
    struct label_list   *next;
    char                *label;         // name of parameter
    char                *replace;       // string that replaces the label
    asm_sym_handle      sym;            // structure definition or local label symbol
    int                 size;           // size of parameter
    int                 factor;         // for local var only
    bool                is_register;    // for arguments only
    union {
        boolbit         is_vararg   :1; // if it is a vararg
        token_idx       count;          // number of element in this label
    } u;
};

struct proc_info {
    regs_list           *regslist;      // list of registers to be saved
    struct {
        label_list      *head;          // head of parameters list
        label_list      *tail;          // tail of parameters list
    }                   params;         // list of parameters
    struct {
        label_list      *head;          // head of local variables list
        label_list      *tail;          // tail of local variables list
    }                   locals;         // list of local variables
    struct {
        label_list      *head;          // head of local labels list
        label_list      *tail;          // tail of local labels list
    }                   labels;         // list of local labels
    std::uint32_t       parasize;       // total no. of bytes used by parameters
    std::uint32_t       localsize;      // total no. of bytes used by local variables
    memtype             mem_type;       // distance of procedure: near or far
    boolbit             is_vararg   :1; // if it has a vararg
    boolbit             pe_type     :1; // prolog/epilog code type 0:8086/186 1:286 and above
    boolbit             is_export      :1; // EXPORT procedure
};

struct parm_list {
    struct parm_list    *next;
    char                *label;         // name of parameter
    char                *replace;       // string that replaces the label
    bool                required;       // is parm required ( T/F )
    char                *def;           // is there a default parm?
    char                delim;          // opening '\''/'"' delimiter of a single quoted string arg, 0 otherwise
};

struct asmline {
    struct asmline      *next;
    char                *line;
    char                paramscount;
};

struct asmlines {
    asmline             *head;
    asmline             *tail;
};

struct fname_list {
    struct fname_list   *next;
    time_t              mtime;
    char                *name;
    char                *fullname;
};
using FNAME = fname_list;

struct local_label {
    struct local_label  *next;
    char                *local;
    size_t              local_len;
    char                *label;
};

struct macro_info {
    struct {
        parm_list       *head;      // head of parameters list
        parm_list       *tail;      // tail of parameters list
    }                   params;     // list of parameters
    struct {
        local_label     *head;      // head of local labels list
        local_label     *tail;      // tail of local labels list
    }                   labels;     // list of local labels
    asmlines            lines;      // the guts of the macro - LL of strings
    const FNAME         *srcfile;
    bool                hidden;     // if true don't print error messages
};

struct lname_info {
    direct_idx          idx;        // lname index
};

struct field_list {
    struct field_list   *next;
    char                *initializer;
    char                *value;
    asm_sym_handle      sym;
};

struct struct_info {
    unsigned            size;       // size in bytes ( including alignment )
    unsigned short      alignment;
    struct {
        field_list      *head;      // head of fields list
        field_list      *tail;      // tail of fields list
    }                   fields;     // list of fields
    boolbit             is_union :1; // MASM UNION: members overlap at offset 0, size = max member
    unsigned            max_size;   // union: largest member size seen so far
};

union entry {
    seg_info            *seginfo;   // info about segment definition
    grp_info            *grpinfo;   // info about group definition
    ext_info            *extinfo;   // info about external definition
    const_info          *constinfo; // info about symbolic integer constants
    proc_info           *procinfo;
    macro_info          *macroinfo;
    lname_info          *lnameinfo;
    struct_info         *structinfo;
};

struct dir_node {
    asm_sym             sym;
    union entry         e;
    std::uint32_t       line_num;   // line number of the directive in source file
    struct dir_node     *next;      // linked list of this type of symbol
    struct dir_node     *prev;      // linked list of this type of symbol
};         // List of grpdef, segdef, pubdef, externdef, included lib
                    // and symbolic integer constants.

struct symbol_queue {
    dir_node_handle     head;
    dir_node_handle     tail;
};     // tables array - queues of symbols of 1 type ie: segments
                    // the data are actually part of the symbol table

/*---------------------------------------------------------------------------*/

/* global structure */

struct a_definition_struct {
    unsigned short      struct_depth;
    stacknode           *struct_stack;      // stack of nested structs being defined
    dir_node_handle     curr_struct;
};

enum assume_reg : int {
    ASSUME_DS = 0,
    ASSUME_ES,
    ASSUME_SS,
    ASSUME_FS,
    ASSUME_GS,
    ASSUME_CS,
    ASSUME_NOTHING,
    ASSUME_ERROR
};

#define ASSUME_FIRST    ASSUME_DS
#define ASSUME_LAST     ASSUME_NOTHING

struct module_info {
    dist_type           distance;       // stack distance;
    mod_type            model;          // memory model;
    lang_type           langtype;       // language;
    bool                model_cmdline;
    bool                def_use32;      // default segment size 32-bit
    bool                def_use32_init; // default segment size from cmdline
    asm_cpu             cpu_init;
    os_type             ostype;         // operating system;
    bool                use32;          // If 32-bit segment is used
    bool                mseg;           // mixed segments (16/32-bit)
    asm_sym_handle      flat_grp;       // FLAT group symbol
    const FNAME         *srcfile;
};                          // Information about the module

#define IS_PROC_FAR()   ( run().ModuleInfo.model == MOD_MEDIUM || run().ModuleInfo.model == MOD_LARGE || run().ModuleInfo.model == MOD_HUGE )

/*---------------------------------------------------------------------------*/

dir_node_handle  AllocD( const char * );

dir_node_handle  dir_insert( const char *, table_type );
void             dir_to_sym( dir_node_handle );
void             dir_change( dir_node_handle, table_type );
void             dir_init( dir_node_handle, table_type );
dir_node_handle  dir_reset( dir_node_handle );
void             dir_requeue( dir_node_handle );
void             dir_fini( dir_node_handle );

std::uint32_t          GetCurrAddr();    // Get offset from current segment

dir_node_handle  GetCurrSeg();
/* Get current segment; NULL means none */

bool             ExtDef( token_buffer *tokbuf, token_idx, bool );    // define an global or external symbol
bool             CommDef( token_buffer *tokbuf, token_idx );         // define an communal symbol
bool             PubDef( token_buffer *tokbuf, token_idx );          // define a public symbol
bool             GrpDef( token_buffer *tokbuf, token_idx );          // define a group
bool             SegDef( token_buffer *tokbuf, token_idx );          // open or close a segment
bool             SetCurrSeg( token_buffer *tokbuf, token_idx );      // open or close a segment in
                                                // the second pass
bool             ProcDef( token_buffer *tokbuf, token_idx, bool );   // define a procedure
bool             ProcEnd( token_buffer *tokbuf, token_idx );         // end a procedure
bool             LocalDef( token_buffer *tokbuf, token_idx );        // define local variables to procedure
bool             ArgDef( token_buffer *tokbuf, token_idx );          // define arguments in procedure
bool             UsesDef( token_buffer *tokbuf, token_idx );         // define used registers in procedure
bool             EnumDef( token_buffer *tokbuf, token_idx );         // handles enumerated values
bool             Ret( token_buffer *tokbuf, token_idx, bool );       // emit return statement from procedure
bool             WritePrologue( const char * ); // emit prologue statement after the
                                                // declaration of a procedure
bool             GetQueueMacroHidden();
bool             MacroDef( token_buffer *tokbuf, token_idx, bool );  // define a macro
bool             MacroEnd( bool );       // end a macro
bool             Startup( token_buffer *tokbuf, token_idx );         // handle .startup & .exit
bool             SimSeg( token_buffer *tokbuf, token_idx );          // handle simplified segment
bool             Include( token_buffer *tokbuf, token_idx );         // handle an INCLUDE statement
bool             IncludeLib( token_buffer *tokbuf, token_idx );      // handle an INCLUDELIB statement
bool             Model( token_buffer *tokbuf, token_idx );           // handle .MODEL statement

bool             CheckForLang( token_buffer *tokbuf, token_idx, lang_type *langtype );

/* Init/fini the information about the module, which are contained in ModuleInfo */
void             ModuleInit();
void             ModuleFini();

bool             ModuleEnd( token_buffer *tokbuf );                  // handle END statement

bool             Locals( token_buffer *tokbuf, token_idx );          // handle [NO]LOCALS statement

bool             Radix( token_buffer *tokbuf, token_idx );

bool             ChangeCurrentLocation( bool relative, std::int32_t value, bool select_data );
bool             OrgDirective( token_buffer *tokbuf, token_idx i );
bool             AlignDirective( asm_token directive, token_buffer *tokbuf, token_idx i );
bool             ForDirective( token_buffer *tokbuf, token_idx, irp_type );

void             DefFlatGroup();
bool             SymIs32( asm_sym_handle sym );

bool             directive( token_buffer *tokbuf, token_idx, asm_token );

void             ProcStackInit();
void             ProcStackFini();

std::uint32_t          GetCurrSegStart();
/* Get offset of segment at the start of current LEDATA record */

#define GetSeg( x )     (dir_node_handle)x->segment

#define SEGISCODE( x )  ( x->seg->e.seginfo->iscode == SEGTYPE_ISCODE )

asm_sym_handle   GetGrp( asm_sym_handle sym );

void             AssumeInit();     // init all assumed-register table
bool             SetAssume( token_buffer *tokbuf, token_idx );       // Assume a register

assume_reg       GetAssume( asm_sym_handle sym, assume_reg );
/* Return the assumed register of the symbol, and determine the frame and
   frame_datum of its fixup */

assume_reg       GetPrefixAssume( asm_sym_handle sym, assume_reg );
/* Determine the frame and frame_datum of a symbol with a register prefix */

bool             FixOverride( token_buffer *tokbuf, token_idx );
/* Get the correct frame and frame_datum for a label when there is a segment
   or group override. */

void             GetSymInfo( asm_sym_handle sym );
/* Store location information about a symbol */
bool             NameDirective( token_buffer *tokbuf, token_idx );

bool             Comment( int, token_buffer *tokbuf, token_idx, const char * ); /* handle COMMENT directives */

bool             AddAlias( token_buffer *tokbuf, token_idx );
void             push( stacknode *&stack, void *elt );
void             *pop( stacknode *&stack );
std::uint32_t          GetCurrSegAlign();
bool             SetUse32Def( bool );

/*---------------------------------------------------------------------------
 *   included from write.c
 *---------------------------------------------------------------------------*/

void             FlushCurrSeg();
const FNAME      *AddFlist( char const *filename );
void             OutSelect( bool );
void             WriteObjModule();
const char       *GetModuleName();
void             ConvertModuleName( char *module_name );
void             AddLinnumDataRef();

/*---------------------------------------------------------------------------
 *   included from asmline.c
 *---------------------------------------------------------------------------*/

const FNAME      *get_curr_srcfile();

}  // namespace cb_wasm
