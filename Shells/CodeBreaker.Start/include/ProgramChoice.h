/* ProgramChoice.h: which build of CodeBreaker a computer runs. */
#ifndef CB_PROGRAM_CHOICE_H
#define CB_PROGRAM_CHOICE_H

#include "CbPlatform.h"

typedef struct CbProgramChoice {
    const char* folder;   /* the build's folder on the stick: "win64" or "win32"; null when none runs here */
    const char* fallback; /* the build to run when that one is not there, or null */
    int window;           /* 1: with no command it opens its window; 0: a command prompt */
} CbProgramChoice;

CB_EXTERN_C_BEGIN

CbProgramChoice ChooseProgram(const CbPlatformInfo* computer);

/* "Windows XP", "Windows 11", ...; "a newer Windows" or "an older Windows" outside the ones known by name. */
const char* GetWindowsName(const CbPlatformInfo* computer);

CB_EXTERN_C_END

#endif /* CB_PROGRAM_CHOICE_H */
