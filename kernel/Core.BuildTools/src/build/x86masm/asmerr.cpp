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
* Description:  Diagnostics routines (errors/warnings/notes, listings)
*
****************************************************************************/

#include <cstdarg>
#include <string>

#include "build/x86masm/base.h"
#include "build/x86masm/asmglob.h"
#include "build/x86masm/directiv.h"
#include "build/x86masm/asminput.h"
#include "build/x86masm/run.h"

namespace cb_wasm {

static void add_text( std::string &to, const char *format, va_list args )
/***********************************************************************/
{
    char    text[2 * MAX_LINE_LEN];

    vsnprintf( text, sizeof( text ), format, args );
    to += text;
}

static void add_formatted( std::string &to, const char *format, ... )
/*******************************************************************/
{
    va_list args;

    va_start( args, format );
    add_text( to, format, args );
    va_end( args );
}

void InternalError()
/******************/
{
    run().err += "Internal error\n";
    throw Stopped{ 2 };
}

static void put_message( const char *prefix, unsigned msgnum, va_list args )
/**************************************************************************
 * a message goes to the error output and into the .err file
 */
{
    const FNAME *fname;
    std::string text;

    print_banner();
    fname = get_curr_srcfile();
    if( run().LineNumber != 0 && fname != nullptr )
        add_formatted( text, "%s(%u): ", fname->name, run().LineNumber );
    if( *prefix != '\0' ) {
        add_formatted( text, "%s %c%03u: ", prefix, *prefix, msgnum );
    } else {
        add_formatted( text, " %03u: ", msgnum );    // (wasm writes a zero byte before the number)
    }
    add_text( text, message_text( msgnum ), args );
    text += '\n';
    run().err += text;
    run().errors += text;
}

void _AsmNote( int level, unsigned msgnum, ... )
/**********************************************/
{
    va_list args;

    if( level <= run().Options.warning_level ) {
        va_start( args, msgnum );
        put_message( "Note!", msgnum, args );
        va_end( args );
    }
}

void AsmNote( int level, unsigned msgnum, ... )
/*********************************************/
{
    va_list args;

    if( level <= run().Options.warning_level ) {
        va_start( args, msgnum );
        put_message( "Note!", msgnum, args );
        va_end( args );
        print_include_file_nesting_structure();
    }
}

void AsmErr( unsigned msgnum, ... )
/*********************************/
{
    va_list args;
    bool    is_last;

    is_last = run().Options.error_limit != -1 && run().Options.error_count >= run().Options.error_limit;
    va_start( args, msgnum );
    put_message( is_last ? "" : "Error!", is_last ? unsigned( ERR_TOO_MANY_ERRORS ) : msgnum, args );
    va_end( args );
    if( is_last )
        throw Stopped{ 1 };
    ++run().Options.error_count;
    print_include_file_nesting_structure();
}

void AsmWarn( int level, unsigned msgnum, ... )
/*********************************************/
{
    va_list args;

    if( level <= run().Options.warning_level ) {
        va_start( args, msgnum );
        if( !run().Options.warning_error ) {
            put_message( "Warning!", msgnum, args );
            ++run().Options.warning_count;
        } else {
            put_message( "Error!", msgnum, args );
            ++run().Options.error_count;
        }
        va_end( args );
        print_include_file_nesting_structure();
    }
}

void AsmError( unsigned msgnum )
/******************************/
{
    AsmErr( msgnum );
}

void AsmWarning( unsigned msgnum )
/********************************/
{
    AsmWarn( 0, msgnum );
}

void Fatal( unsigned msg, ... )
/******************************
 * the messages it is called with end with the name of the file, if they name one
 */
{
    va_list args;

    print_banner();
    run().out += message_text( MSG_ERROR );
    run().out += message_text( msg );
    switch( msg ) {
    case CANNOT_OPEN_FILE:
    case CANNOT_CLOSE_FILE:
    case OBJECT_FILE_ERROR:
        va_start( args, msg );
        run().out += va_arg( args, const char * );
        va_end( args );
        break;
    default:
        break;
    }
    run().out += '\n';
    throw Stopped{ 3 };
}

void LstMsg( const char *format, ... )
/************************************/
{
    va_list args;

    va_start( args, format );
    add_text( run().listing, format, args );
    va_end( args );
}

void print_banner()
/*****************/
{
    if( !run().Options.banner_printed ) {
        run().Options.banner_printed = true;
        if( !run().Options.quiet ) {
            run().out += "Open Watcom x86 Assembler, as part of CodeBreaker\n";
        }
    }
}

void PrintStats()
/***************/
{
    add_formatted( run().out, "%s: %u lines, %d warnings, %d errors\n", run().ModuleInfo.srcfile->name, run().LineNumber,
                   run().Options.warning_count, run().Options.error_count );
}

}  // namespace cb_wasm
