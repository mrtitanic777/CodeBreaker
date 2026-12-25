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
* Description:  Include appropriate header defining POSIX I/O function.
*
****************************************************************************/


#ifndef _WIO_H_INCLUDED
#define _WIO_H_INCLUDED

#include <fcntl.h>
#include <sys/stat.h>
  #if defined( _WIN32 )
    #include <direct.h>
    #include <io.h>
  #endif
  #if defined( _MSC_VER )
    #include <stdio.h>
  

  #endif


/*
 * MACROS to unify file permision
 *
 */

    #define PMODE_R         (S_IREAD)
    #define PMODE_W         (S_IWRITE)
#define PMODE_RW            (PMODE_R | PMODE_W)

#endif
