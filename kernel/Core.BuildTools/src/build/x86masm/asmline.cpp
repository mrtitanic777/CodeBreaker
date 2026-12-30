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
* Description:  processing input line data and line queueing for macros
*
****************************************************************************/

#include <string>
#include <string_view>
#include <vector>

#include "build/x86masm/base.h"
#include "build/x86masm/asmglob.h"
#include "build/x86masm/directiv.h"
#include "build/x86masm/condasm.h"
#include "build/x86masm/asmexpnd.h"
#include "build/x86masm/macro.h"
#include "build/x86masm/asminput.h"
#include "build/x86masm/run.h"

namespace cb_wasm {

struct line_list {
    struct line_list    *next;
    char                *line;
};

/*
 * NOTE: the line queue is now a STACK of line queues
 *       when a macro is being expanded, we push a new line queue on the stack
 *       thus there is 1 queue on the stack for every level of nesting in macros
 */
struct input_queue {
    struct {
        line_list       *head;
        line_list       *tail;
    }                   lines;
    struct input_queue  *next;
};

struct file_list {
    struct file_list    *next;
    union {
        SourceFile      *fp;
        input_queue     *data;
    } u;
    const FNAME         *srcfile;   /* name of include file */
    std::uint32_t       line_num;   /* current line in parent file */
    bool                is_a_file;
    bool                hidden;
};

namespace {

// What this file keeps for a run.
struct State {
    input_queue      *line_queue  = nullptr;    // line queue
    file_list        *file_stack  = nullptr;    // top of included file stack
    std::vector<std::string> IncludePath;
};

State& state() { return Run::part<State>(); }

}  // namespace

static bool get_asmline( char *ptr, unsigned max, SourceFile *fp )
/**********************************************************/
{
    int         quote = '\0';
    bool        skip;
    int         c;
    bool        got_something;
    /*
     * blow away any comments
     * look for ';'
     * note that ';' are ok in quoted strings
     */
    skip = false;
    got_something = false;
    for( ;; ) {
        c = fp->next();
        /*
         * copy the line until we hit a NULL, newline, or ';' not in a quote
         */
        switch( c ) {
        case '\t':
        case ' ':
            if( (run().Options.mode & MODE_TASM)
              && ( quote == '\0' )
              && got_something
              && ( *(ptr - 1) == '\\' ) ) {
                skip = true;
            }
            break;
        case '\'':
        case '"':
        case '`':
            if( quote == '\0' ) {
                quote = c;
            } else if( c == quote ) {
                quote = '\0';
            }
            break;
        case '<':
            if( quote == '\0' ) {
                quote = '>';
            }
            break;
        case '>':
            if( c == quote ) {
                quote = '\0';
            }
            break;
        case ';':
            if( quote != '\0' ) {
                break;
            }
            skip = true;
            break;
        case '\r':
            /*
             * don't store '\r' character in string
             */
            continue;
        case '\n':
            /*
             * if continuation character found, pass over newline
             */
            if( got_something
              && ( *(ptr - 1) == '\\' ) ) {
                ptr--;
                max++;
                run().LineNumber++;
                skip = false;
                /*
                 * does not save the '\n' character after the continuation
                 * character '\\' in the string
                 */
                continue;
            }
            *ptr = '\0';
            /* fall through */
        case '\0':
            /*
             * we have found the end of the line
             */
            return( true );
        case 0x1A:
            /*
             * DOS text files may use Ctrl-Z as an end-of-file marker.
             * It can appear before the physical end of file (CP/M-era
             * files), so seek to physical EOF to stop all subsequent
             * reads from returning data past the logical end.
             */
            fp->to_end();
            /* fall through */
        case EOF:
            *ptr = '\0';
            return( got_something );
        }
        if( !skip ) {
            *ptr++ = (char)c;
            if( --max <= 1 )
                skip = true;
            got_something = true;
        }
    }
}

void PushLineQueue()
/************************/
{
    input_queue *added;

    added = MemAllocSafe( sizeof( input_queue ) );
    added->next = state().line_queue;
    added->lines.head = nullptr;
    added->lines.tail = nullptr;
    state().line_queue = added;
}

bool PopLineQueue()
/************************
 * remove a line queue from the top of the
 * stack & throw it away
 */
{
    input_queue *tmp;

    /*
     * pop the line_queue stack
     */
    tmp = state().line_queue;
    run().in_prologue = false;
    if( tmp == nullptr )
        return( false );
    state().line_queue = state().line_queue->next;
    MemFree( tmp );
    return( true );
}

bool GetQueueMacroHidden()
/******************************/
{
    if(( state().file_stack != nullptr )
      && !state().file_stack->is_a_file ) {
        return( state().file_stack->hidden );
    } else {
        return( false );
    }
}

static line_list *enqueue()
/*******************************/
{
    line_list   *added;

    if( state().line_queue == nullptr ) {
        state().line_queue = MemAllocSafe( sizeof( input_queue ) );
        state().line_queue->next = nullptr;
        state().line_queue->lines.tail = nullptr;
        state().line_queue->lines.head = nullptr;
    }
    added = MemAllocSafe( sizeof( line_list ) );
    /*
     * add new item to the end of list
     */
    added->next = nullptr;
    if( state().line_queue->lines.head == nullptr ) {
        state().line_queue->lines.head = added;
    } else {
        state().line_queue->lines.tail->next = added;
    }
    state().line_queue->lines.tail = added;

    return( added );
}

static file_list *push_flist( const char *name, bool is_a_file )
/**************************************************************/
{
    file_list   *added;

    added = MemAllocSafe( sizeof( file_list ) );
    added->next = state().file_stack;
    state().file_stack = added;
    added->line_num = run().LineNumber;
    added->is_a_file = is_a_file;
    added->hidden = false;
    if( !is_a_file ) {
        dir_node_handle dir;

        dir = (dir_node_handle)AsmGetSymbol( name );
        run().LineNumber = dir->line_num;
        added->srcfile = dir->e.macroinfo->srcfile;
    } else {
        added->srcfile = AddFlist( name );
        run().LineNumber = 0;
    }
    return( added );
}

const FNAME *get_curr_srcfile()
/***********************************/
{
    return( ( state().file_stack == nullptr ) ? run().ModuleInfo.srcfile : state().file_stack->srcfile );
}

void print_include_file_nesting_structure()
/***********************************************/
{
    file_list       *tmp;

    tmp = state().file_stack;
    if( tmp == nullptr )
        return;

    for( ; tmp != nullptr ; ) {
        if( tmp->next == nullptr )
            break;
        if( !tmp->hidden ) {
            if( tmp->is_a_file ) {
                _AsmNote( 0, NOTE_INCLUDED_BY, tmp->next->srcfile->name, tmp->line_num );
            } else {
                _AsmNote( 0, NOTE_MACRO_CALLED_FROM, tmp->next->srcfile->name, tmp->line_num );
            }
        }
        tmp = tmp->next;
    }

    if( !tmp->hidden ) {
        if( tmp->is_a_file ) {
            _AsmNote( 0, NOTE_INCLUDED_BY, run().ModuleInfo.srcfile->name, tmp->line_num );
        } else {
            _AsmNote( 0, NOTE_MACRO_CALLED_FROM, run().ModuleInfo.srcfile->name, tmp->line_num );
        }
    }
}

void InputQueueLine( const char *line )
/*************************************/
{
    line_list   *added;

    added = enqueue();
    added->line = MemStrdupSafe( line );
}

static SourceFile *open_file_in_include_path( const char *name, std::string &fullpath )
/************************************************************************************/
{
    while( isspace( (unsigned char)*name ) )
        name++;

    for( const std::string &folder : state().IncludePath ) {
        fullpath = folder;
        if( !fullpath.empty() && !is_path_end( fullpath.back() ) )
            fullpath += DIR_SEP;
        fullpath += name;
        SourceFile *fp = open_source( fullpath.c_str() );
        if( fp != nullptr )
            return( fp );
    }
    return( nullptr );
}

bool InputQueueFile( const char *path )
/*************************************/
{
    SourceFile  *fp;
    file_list   *added;
    std::string fullpath;

    fp = open_source( path );
    if( fp == nullptr ) {
        fp = open_file_in_include_path( path, fullpath );
        if( fp == nullptr ) {
            AsmErr( CANNOT_OPEN_INCLUDE_FILE, path );
            return( RC_ERROR );
        }
        added = push_flist( fullpath.c_str(), true );
    } else {
        added = push_flist( path, true );
    }
    added->u.fp = fp;
    return( RC_OK );
}

static char *input_get( char *string )
/************************************/
{
    line_list   *inputline;
    file_list   *inputfile;

    /*
     * Check the line_queue first; then the file_stack
     */
    run().Globals.expand_count = 0;
    while( state().line_queue != nullptr ) {
        if( state().line_queue->lines.head != nullptr ) {
            inputline = state().line_queue->lines.head;
            strcpy( string, inputline->line );
            state().line_queue->lines.head = inputline->next;
            if( state().line_queue->lines.head == nullptr )
                state().line_queue->lines.tail = nullptr;
            MemFree( inputline->line );
            MemFree( inputline );
            return( string );
        }
        PopLineQueue();
    }

    while( state().file_stack != nullptr ) {
        inputfile = state().file_stack;
        if( inputfile->is_a_file ) {
            if( get_asmline( string, MAX_LINE_LEN, inputfile->u.fp ) ) {
                run().LineNumber++;
                return( string );
            }
            /*
             * EOF is reached
             */
            close_source( inputfile->u.fp );
        } else {
            /*
             * this "file" is just a line queue for a macro
             */
            inputline = inputfile->u.data->lines.head;
            run().LineNumber++;
            if( inputline != nullptr ) {
                strcpy( string, inputline->line );
                inputfile->u.data->lines.head = inputline->next;
                MemFree( inputline->line );
                MemFree( inputline );
                return( string );
            }
            MacroEnd( false );
            MemFree( inputfile->u.data );
        }
        state().file_stack = inputfile->next;
        run().LineNumber = inputfile->line_num;
        MemFree( inputfile );
    }
    return( nullptr );
}

char *ReadTextLine( char *string )
/*********************************
 * get a new line, first checking the line queue & the file stack,
 * then looking in the assembly file itself
 * put it into string and return a pointer to the front
 */
{

    char *line;

    string[0] = '\0';
    line = input_get( string );
    if( line != nullptr ) {
        return( line );
    }
    if( !get_asmline( string, MAX_LINE_LEN, run().source ) ) {
        return( nullptr );
    }
    run().LineNumber++;
    return( string );
}

static char *join_multiline_cmds( char *line, size_t max_len )
/************************************************************/
{
    size_t  linelen;
    size_t  i;

    /*
     * Trailing-comma line continuation is accepted in WATCOM and MASM 6
     * compatible modes. TASM MASM mode follows MASM 5 behavior and treats
     * the comma as a blank trailing argument (`mymacro 1,`).
     */
    if( (run().Options.mode & (MODE_TASM | MODE_MASM5)) == (MODE_TASM | MODE_MASM5) )
        return( line );
    linelen = strlen( line );
    /*
     * if the last non-whitespace character is a comma
     * join the next line on
     */
    for( i = linelen; i; --i ) {
        if( !isspace( line[ i - 1 ] ) ) {
            if( line[ i - 1 ] == ',' )
                ScanLine( line + linelen, max_len - linelen );
            break;
        }
    }
    return( line );
}

bool    ScanLine( char *string, size_t max_len )
/**********************************************/
{
    char        *line;
    char        buffer[MAX_LINE_LEN];
    size_t      len;

    line = ( max_len < MAX_LINE_LEN ) ? buffer : string;
    line = ReadTextLine( line );
    if( line != nullptr ) {
        prep_line_for_conditional_assembly( line );
        if( line != string ) {          /* comparing the pointers */
            len = strlen( line ) + 1;
            if( len <= max_len ) {
                memcpy( string, line, len );
            } else {
                AsmError( ASM_CODE_TOO_LONG );
                return( false );
            }
        }
        join_multiline_cmds( string, max_len );
    }
    return( line != nullptr );
}

void AsmCodeByte( unsigned char byte )
/************************************/
{
    if( run().CurrSeg != nullptr ) {
        if( run().CurrSeg->seg->e.seginfo->iscode == SEGTYPE_UNDEF ) {
            run().CurrSeg->seg->e.seginfo->iscode = SEGTYPE_ISCODE;
        }
    }
    OutSelect( false );
    AsmByte( byte );
}

void AsmDataByte( unsigned char byte )
/************************************/
{
    OutSelect( true );
    AsmByte( byte );
}

static bool CheckHaveSeg()
/******************************/
{
    if( run().CurrSeg != nullptr )
        return( true );

    if( run().CheckSeg ) {
        AsmError( DATA_EMITTED_WITH_NO_SEGMENT );
        run().write_to_file = false;
        run().CheckSeg = false;
    }
    return( false );
}

void AddItemToIncludePath( const char *path_list, const char *end )
/*****************************************************************/
{
    std::string_view    list( path_list, end == nullptr ? strlen( path_list ) : size_t( end - path_list ) );

    while( !list.empty() ) {
        const std::size_t   length = list.find( PATH_LIST_SEP );
        std::string         folder;

        for( char c : list.substr( 0, length ) ) {      // (without quotes, and blanks at its ends)
            if( c != '"' && ( c != ' ' || !folder.empty() ) ) {
                folder += ( c == '/' ) ? DIR_SEP : c;
            }
        }
        while( !folder.empty() && folder.back() == ' ' )
            folder.pop_back();
        if( !folder.empty() )
            state().IncludePath.push_back( folder );
        list = length == std::string_view::npos ? std::string_view() : list.substr( length + 1 );
    }
}

void PushMacro( const char *name, bool hidden )
/*********************************************/
{
    file_list *added;

    added = push_flist( name, false );
    added->u.data = state().line_queue;
    added->hidden = hidden;
    state().line_queue = state().line_queue->next;
}

void AsmByte( unsigned char byte )
/*********************************
 * Write a byte to the object file
 */
{
    if( CheckHaveSeg() ) {
        (run().CurrSeg->seg->e.seginfo->current_loc)++;
        if( run().CurrSeg->seg->e.seginfo->length < run().CurrSeg->seg->e.seginfo->current_loc  ) {
            run().CurrSeg->seg->e.seginfo->length = run().CurrSeg->seg->e.seginfo->current_loc;
        }
        if( run().Parse_Pass != PASS_1
          && run().write_to_file ) {
            run().AsmCodeBuffer[run().BufSize++] = byte;
            if( run().BufSize >= MAX_LEDATA_THRESHOLD ) {
                FlushCurrSeg();
            }
        }
    }
    run().PassTotal++;
}

void AsmLine( const char *string )
/********************************/
{
    token_idx       count;
    token_buffer    tokbuf;

    if( AsmScan( &tokbuf, string ) ) {
        run().write_to_file = false;
        return;
    }
    /*
     * A lone text equate used as a statement ( name EQU <text> ; then  name )
     * must be substituted before the macro/statement is decided -- the VMM DDK's
     * EndProc invokes  ??_ends  whose text is the matching segment-close macro
     * name (e.g. VxD_LOCKED_CODE_ENDS).  ExpandMacro only recognises a macro
     * NAME token, so expand the leading const first, then let ExpandMacro run.
     * Guarded to count==1 so a definition ( name EQU ... ) LHS is never expanded.
     */
    if( tokbuf.count == 1 && tokbuf.tokens[0].token_class == TC_ID ) {
        bool expanded;
        if( ExpandSymbol( &tokbuf, 0, false, &expanded ) ) {
            run().write_to_file = false;
            return;
        }
    }
    if( ExpandMacro( &tokbuf ) ) {
        run().write_to_file = false;
        return;
    }
    if( tokbuf.count > 0 ) {
        if( tokbuf.count > 1 ) {
            if( ExpandTheWorld( &tokbuf, 1, true, true ) ) {
                run().write_to_file = false;
                return;
            }
        }
        if( run().CurrProc != nullptr
          && !run().DefineProc ) {
            for( count = 0; count < tokbuf.count; count++ ) {
                bool expanded;
                if( ExpandProcString( &tokbuf, count, &expanded ) ) {
                    run().write_to_file = false;
                    return;
                }
                if( expanded ) {
                    return;
                }
            }
        }
        if( AsmParse( &tokbuf, string ) ) {
            run().write_to_file = false;
        }
    }
}

}  // namespace cb_wasm
