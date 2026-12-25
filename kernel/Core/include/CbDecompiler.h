/* CbDecompiler.h: Core.dll's Dc functions: programs opened for decompiling, and their functions as C.

   A program is opened from its description (the lines decompiler.cc documents: where its bytes go in memory and what is
   known for certain of its code), appears as \Programs\<name>, and stays ready until its last handle closes: the
   processor's description is read and the analysis set up once, not once per request. What a function decompiled to is
   kept with the program, so asking again only copies it. Any thread may call; two asking for one function share the work. */
#ifndef CB_DECOMPILER_H
#define CB_DECOMPILER_H

#include "CbCore.h"

CB_EXTERN_C_BEGIN

/* What DcOpenProgram is asked for besides the C. */
#define CB_PROGRAM_STRUCTURES ((uint32_t)0x00000001) /* recover structures from field accesses */
#define CB_PROGRAM_L2 ((uint32_t)0x00000002)         /* write each function's L2 document */
#define CB_PROGRAM_FRAME16 ((uint32_t)0x00000004)    /* the L2 says where a 16-bit function keeps each local */

typedef struct CbProgramRequest {
    uint32_t size;            /* the caller sets sizeof(CbProgramRequest) */
    uint32_t options;         /* CB_PROGRAM_* */
    uint32_t maxInstructions; /* a longer function is given up; 0: 20000 */
    uint32_t objectFlags;     /* 0, CB_OBJECT_PERMANENT, CB_OBJECT_UNIQUE_NAME or both */
    const char* name;         /* its name in \Programs (UTF-8) */
    const char* description;
    size_t descriptionSize;
} CbProgramRequest;

typedef struct CbProgramInfo {
    uint32_t size; /* the caller sets sizeof(CbProgramInfo) */
    uint32_t functionCount;
    uint32_t decompiledCount; /* the functions whose C is kept */
    uint32_t analysisCount;   /* the analyses set up: as many as worked on it at once */
} CbProgramInfo;

/* Starts the decompiler, once per process: the folder of processor descriptions (UTF-8), the memory all analyses may hold
   and the time one function may take. A function over a limit fails; the process goes on. Core.dll stays loaded from
   then on. */
CB_API CbStatus CB_CALL DcInitialize(const char* languages, uint64_t memoryLimit, uint32_t secondsPerFunction);

/* Opens a program. When it cannot, `reason` (NULL, or `reasonSize` bytes) says why. */
CB_API CbStatus CB_CALL DcOpenProgram(const CbProgramRequest* request, CbHandle* program, char* reason, size_t reasonSize);
CB_API CbStatus CB_CALL DcQueryProgram(CbHandle program, CbProgramInfo* info);
/* Its functions in the description's order: `address` and `name` of CbFunctionInfo. */
CB_API CbStatus CB_CALL DcEnumerateFunctions(CbHandle program, uint32_t index, CbFunctionInfo* function);

/* The index-th function as the decompiler writes it: a marker, notes on what it touches, its C, or why it has none.
   `required` gets the size with the terminator; CB_STATUS_BUFFER_TOO_SMALL when `capacity` is less (it is kept: calling
   again with room does no work twice). CB_STATUS_UNHANDLED_EXCEPTION when its analysis crashed: only this function is
   lost. */
CB_API CbStatus CB_CALL DcDecompileFunction(CbHandle program, uint32_t index, char* text, size_t capacity, size_t* required);
/* Every function not yet decompiled, on `threads` threads (0: one per processor), at most 64. */
CB_API CbStatus CB_CALL DcDecompileProgram(CbHandle program, uint32_t threads);
/* Forgets the C that is kept; the analyses stay ready. */
CB_API CbStatus CB_CALL DcDiscardResults(CbHandle program);

CB_EXTERN_C_END

#endif /* CB_DECOMPILER_H */
