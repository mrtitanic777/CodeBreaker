/* CbBuild.h: Core.dll's Bd functions: the tools that make programs from source: the C compiler (WinCompiler, CodeBreaker's
   own, for 16-bit and 32-bit x86 code), the linker and the assemblers (CodeBreaker's own; x86asm is NASM's, with a MASM mode).

   One call is one run of a tool, as its program would run given the same arguments, folder and variables: the same files
   written, the same messages, the same exit code. Any thread may call, and runs on different threads go on at the same time:
   each has its own state and its own folder (the process's working folder is never moved). A run that crashes ends with
   CB_STATUS_UNHANDLED_EXCEPTION; the process and later runs go on. The compilers and the linker are Windows only for now:
   elsewhere they return CB_STATUS_NOT_IMPLEMENTED. The assembler runs on every system. */
#ifndef CB_BUILD_H
#define CB_BUILD_H

#include "CbCore.h"

CB_EXTERN_C_BEGIN

typedef struct CbBuildInfo {
    uint32_t size;         /* the caller sets sizeof(CbBuildInfo) */
    uint32_t isAvailable;  /* 0: this system's kernel has no compilers and no linker */
    char ownCompiler[72];  /* a hash of what WinCompiler is made of: an object is made again when it changes */
    char ownLinker[72];    /* the same of CodeBreaker's own linker */
    char ownAssembler[72]; /* and of its assembler */
} CbBuildInfo;

#define CB_TOOL_OUTPUT ((uint32_t)1) /* what the program writes to its standard output */
#define CB_TOOL_ERRORS ((uint32_t)2) /* and to its error output */

/* Routines the kernel calls back before the function they were given to returns. They must not throw. */
typedef void(CB_CALL* CbToolTextRoutine)(void* context, uint32_t stream, const char* text, size_t size);

typedef struct CbToolVariable {
    const char* name;
    const char* value;
} CbToolVariable;

typedef struct CbToolFile {
    const char* name; /* UTF-8 */
    const void* bytes;
    size_t size;
} CbToolFile;

/* Gets a file the run wrote, by the name the run was given for it (or its full name). */
typedef void(CB_CALL* CbToolWriteRoutine)(void* context, const CbToolFile* file);

typedef struct CbToolRun {
    uint32_t size; /* the caller sets sizeof(CbToolRun) */
    uint32_t argumentCount;
    const char* const* arguments; /* what follows the program's name on its command line */
    const char* folder;           /* the folder its relative names are in (UTF-8) */
    const CbToolVariable* variables; /* environment variables for this run; the others are the process's */
    uint32_t variableCount;
    int32_t exitCode;       /* set when the call succeeds */
    CbToolTextRoutine text; /* gets each stream that is not empty, whole, once; when the call fails, why (CB_TOOL_ERRORS) */
    void* context;
    /* Files given in memory, read in place of the disk's (a relative name is in `folder`; the bytes stay good until the call
       returns), and, when `wrote` is not NULL, what gets the object a tool makes, which is then not written to the disk.
       Each tool says below which of the two it takes. The assembler has these in CbAssembly and looks at neither. */
    const CbToolFile* files;
    size_t fileCount;
    CbToolWriteRoutine wrote;
} CbToolRun;

/* WinCompiler's own compiler, for 16-bit and for 32-bit code. It takes the switches of Microsoft's cl, finds <...> in the folders
   of the variable INCLUDE, and writes to the disk alone. `files` are headers and sources it reads from memory: no `wrote`. */
#define CB_COMPILER_OWN_16 ((uint32_t)116)
#define CB_COMPILER_OWN_32 ((uint32_t)132)

CB_API CbStatus CB_CALL BdQueryTools(CbBuildInfo* info);
/* One compile. `compiler`: CB_COMPILER_*. CB_STATUS_SUCCESS when the compiler ran, whatever it made of the source: `exitCode`
   says that. */
CB_API CbStatus CB_CALL BdCompileSource(uint32_t compiler, CbToolRun* run);
/* One link. It takes `files`. */
CB_API CbStatus CB_CALL BdLinkProgram(CbToolRun* run);

/* WinCompiler's own LINK, LIB, IMPLIB and RC, called as makefiles call Microsoft's: their arguments and exit codes, for 16-bit and for 32-bit
   programs. The linker reads the variables LINK and LIB, the resource compiler INCLUDE. Files are read and written on the disk alone: no `files`, no `wrote`. */
#define CB_LINKER_OWN_16 ((uint32_t)16)
#define CB_LINKER_OWN_32 ((uint32_t)32)
#define CB_LIBRARIAN_OWN_16 ((uint32_t)116)
#define CB_LIBRARIAN_OWN_32 ((uint32_t)132)
#define CB_IMPORT_LIBRARIAN_OWN_16 ((uint32_t)316)
#define CB_RESOURCE_COMPILER_OWN_16 ((uint32_t)216)
#define CB_RESOURCE_COMPILER_OWN_32 ((uint32_t)232)
/* WinCompiler's own assembler, for MASM 6's language, called as makefiles call Microsoft's ML (/c /Fo ...), or as our module builds call one (-q -fo=...): then
   the exit code is the number of errors. It takes `files` and `wrote`. */
#define CB_ASSEMBLER_X86 ((uint32_t)86)
/* One run of the tool CB_LINKER_OWN_*, CB_LIBRARIAN_OWN_*, CB_IMPORT_LIBRARIAN_OWN_16, CB_RESOURCE_COMPILER_OWN_* or CB_ASSEMBLER_X86. */
CB_API CbStatus CB_CALL BdRunOwnTool(uint32_t tool, CbToolRun* run);

/* The assembler reads and writes no file itself: a run is wholly in memory. */
/* Gives a file the run asks for that is not among `files` (an include), by its full name: 1 and its bytes, which stay good until
   the next call or the end of the run, or 0 when there is none. */
typedef uint32_t(CB_CALL* CbToolReadRoutine)(void* context, const char* name, CbToolFile* file);

typedef struct CbAssembly {
    uint32_t size;    /* the caller sets sizeof(CbAssembly) */
    uint32_t hasCrLf; /* 1: the text it writes (listing, map, messages) has CR LF line ends */
    const CbToolFile* files; /* by full path; a relative name is in the run's folder */
    size_t fileCount;
    CbToolReadRoutine read; /* or NULL */
    CbToolWriteRoutine write;
    void* context;
} CbAssembly;

/* One run of the assembler. Its arguments are NASM's; it looks at no variables. */
CB_API CbStatus CB_CALL BdAssembleSource(CbToolRun* run, const CbAssembly* assembly);

CB_EXTERN_C_END

#endif /* CB_BUILD_H */
