/* clibext_state.h -- the variables of clibext.cpp for one run of the compiler: the run holds them as a member (see the run header) */
#pragma once
    #include <stddef.h> /* need to load _comdef.h */
    #include <stdlib.h>
    #include <stdio.h>
    #include <string.h>
    #include <errno.h>
    #include <time.h>
  #if defined( _WIN32 )
    #include <windows.h>
    #include "_dtaxxx.h"
    #include "ntext.h"
  #endif
    #include "wio.h"
    #include <string.h>
    #include <ctype.h>
    #include <errno.h>
  #if defined( _WIN32 )
    #include <windows.h>
    #include "_dtaxxx.h"
    #include "ntext.h"
  #endif
    #include "wio.h"
    #include "wreslang.h"
#include "clibint.h"
#include "clibext.h"

struct ClibextFileState {
};
