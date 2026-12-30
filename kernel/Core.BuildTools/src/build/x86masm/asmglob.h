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
* Description:  WASM main header file contains globals and limits
*
****************************************************************************/

#pragma once

#include "build/x86masm/base.h"
#include <concepts>
#include <string>

#include "build/x86masm/asmconst.h"
#include "build/x86masm/asmerr.h"
#include "build/x86masm/asmins.h"
#include "build/x86masm/asmdefs.h"

namespace cb_wasm {

#define EXIT_ERROR              1

#define EMPTY                   -2

/* these come back from the jmp() routine as jump_flags */
#define SCRAP_INSTRUCTION       3
#define INDIRECT_JUMP           4

#define CMPSIM(s,c)     strcmp( s, c )
#define CMPSIMBEG(sb,c) strncmp( sb, c, strlen( c ) )
#define CMPSIMEND(se,c) strcmp( se - strlen( c ), c )

#define CMPLIT(s,c)     strcmp( s, c )
#define CMPLITBEG(sb,c) strncmp( sb, c, sizeof( c ) - 1 )
#define CMPLITEND(se,c) strcmp( se - ( sizeof( c ) - 1 ), c )

#define CATSTR(s,c,l)   strncpy( s, c, l ) + l

#define BIT_012                 0x07
#define BIT_345                 0x38
#define BIT_67                  0xC0
#define NOT_BIT_012             0xF8
#define NOT_BIT_345             0xC7
#define NOT_BIT_67              0x3F

#define BYTE_1                  1
#define BYTE_2                  2
#define BYTE_4                  4
#define BYTE_6                  6
#define BYTE_8                  8
#define BYTE_10                 10
#define BYTE_16                 16

#define IS_VALID_ID_CHAR_FIRST(ch)  (isalpha(ch) || ch=='_' || ch=='@' || ch=='$' || ch=='?')
#define IS_VALID_ID_CHAR(ch)        (isalnum(ch) || ch=='_' || ch=='@' || ch=='$' || ch=='?')

enum fpe {
    DO_FP_EMULATION,
    NO_FP_EMULATION,
    NO_FP_ALLOWED
};

struct sw_data {
    bool    protect_mode;
    int     cpu;
    int     fpu;
    int     mem_model;
    int     fpt;
};

#define DELIM                   " ,\t\0"
#define T_UNDEFINED             -1

enum {
    PASS_1 = 0,
    PASS_2
};


#define ERR_EXT "err"
#define LST_EXT "lst"

#define OBJ_EXT "obj"

enum smode {
    MODE_MASM6  = 0,
    MODE_MASM5  = 1,
    MODE_WATCOM = 2,
    MODE_TASM   = 4,
    MODE_IDEAL  = 8
};

struct global_options {
    bool        sign_value;     /* true -> WORD & DWORD are only unsigned
                                   signed #'s are SWORD & SDWORD instead. */
    bool        stop_at_end;
    bool        quiet;
    bool        banner_printed;
    bool        debug_info;
    bool        output_comment_data_in_code_records;
    bool        symbols_nocasesensitive;

    /* error handling stuff */
    int         error_count;
    int         warning_count;
    int         error_limit;
    int         warning_level;
    bool        warning_error;

    char        *code_class;
    char        *data_seg;
    char        *text_seg;
    char        *module_name;

    char        *default_name_mangler;
    bool        allow_c_octals;
    bool        emit_dependencies;
    bool        use_stdcall_at_number;
    bool        mangle_stdcall;
    bool        write_listing;
    bool        watcom_params_passed_by_regs;
    smode       mode_init;
    smode       mode;
    int         locals_len;
    char        locals_prefix[3];
    char        trace_stack;
    bool        optimization;
};

struct global_vars {
    uint    code_seg;
    bool    data_in_code;       /* have we just written data to a code seg */
    bool    dosseg;             /* have we seen a .dosseg directive */
    std::uint16_t sel_idx;
    std::uint32_t sel_start;
    uint    expand_count;
    uint    for_counter;
};

std::string file_named( const std::string &pattern, const char *extension );
bool StoreConstant( const char *name, const char *value, bool redefine );

const asm_ins    *get_instruction( const char *string );

// Sets of flags, and numbers that are counted.
enum assume_reg : int;

template <class E>
concept IsSet = std::same_as<E, asm_cpu> || std::same_as<E, OPNDTYPE> || std::same_as<E, smode>;
template <class E>
concept IsCounted = std::same_as<E, operand_idx> || std::same_as<E, asm_token> || std::same_as<E, assume_reg>;
template <IsSet E>
constexpr E operator|( E a, E b ) { return static_cast<E>( static_cast<unsigned>( a ) | static_cast<unsigned>( b ) ); }
template <IsSet E>
constexpr E operator&( E a, E b ) { return static_cast<E>( static_cast<unsigned>( a ) & static_cast<unsigned>( b ) ); }
template <IsSet E>
constexpr E operator~( E a ) { return static_cast<E>( ~static_cast<unsigned>( a ) ); }
template <IsSet E>
constexpr E &operator|=( E &a, E b ) { return a = a | b; }
template <IsSet E>
constexpr E &operator&=( E &a, E b ) { return a = a & b; }
template <IsCounted E>
constexpr E operator++( E &a, int ) { const E was = a; a = static_cast<E>( a + 1 ); return was; }
template <IsCounted E>
constexpr E operator--( E &a, int ) { const E was = a; a = static_cast<E>( a - 1 ); return was; }

}  // namespace cb_wasm
