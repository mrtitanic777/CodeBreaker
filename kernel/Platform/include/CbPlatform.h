/* CbPlatform.h: Platform.dll, the HAL. Every other component reaches the operating system only through these. */
#ifndef CB_PLATFORM_H
#define CB_PLATFORM_H

#include "CbAbi.h"
#include "CbStatus.h"

CB_EXTERN_C_BEGIN

typedef struct CbPlatformInfo {
    uint32_t size;            /* the caller sets sizeof(CbPlatformInfo): newer fields are added at the end */
    uint32_t pointerBits;     /* this program's: 32 or 64 */
    uint32_t processorCount;
    char operatingSystem[32]; /* "Windows", "Linux", ... */
    uint32_t nativeBits;      /* the operating system's own: 64 for a 32-bit program on 64-bit Windows */
    uint32_t systemMajor;     /* the operating system's real version: 5.1.2600 is Windows XP, 10.0.22000 Windows 11 */
    uint32_t systemMinor;
    uint32_t systemBuild;
    uint32_t ownsConsole;     /* 1 when this program is the only one on its console: it was started by a double click */
    uint64_t memoryBytes;     /* the computer's memory */
    char processor[16];       /* the computer's, not the program's: "x86", "x64", "arm64" */
} CbPlatformInfo;

/* The size of CbPlatformInfo before nativeBits: the least a caller may pass. */
#define CB_PLATFORM_INFO_SIZE_1 44u

/* Opaque handles to an open file and a loaded module; Platform owns what they point to. */
typedef struct CbPlatformFile* CbPlatformFileHandle;
typedef struct CbPlatformModule* CbPlatformModuleHandle;

CB_API CbStatus CB_CALL CbPlatform_GetInfo(CbPlatformInfo* info);

/* The name of a status code ("CB_STATUS_NOT_FOUND"), or "CB_STATUS_UNKNOWN"; a static string, never freed. */
CB_API const char* CB_CALL CbPlatform_GetStatusName(CbStatus status);

/* Now, in 100 ns units since 1601-01-01 UTC (the Windows FILETIME epoch). */
CB_API uint64_t CB_CALL CbPlatform_QuerySystemTime(void);

/* A clock that never goes back, in 100 ns units from an arbitrary start. */
CB_API uint64_t CB_CALL CbPlatform_QueryMonotonicTime(void);

/* Writes `text` and a newline to the debugger (where there is one) and to standard error. */
CB_API void CB_CALL CbPlatform_DebugPrint(const char* text);

/* Opens an existing file for reading; `path` is UTF-8. */
CB_API CbStatus CB_CALL CbPlatform_OpenFile(const char* path, CbPlatformFileHandle* file);
CB_API CbStatus CB_CALL CbPlatform_GetFileSize(CbPlatformFileHandle file, uint64_t* size);
/* Reads up to `size` bytes at `offset`; `bytesRead` gets how many were read (fewer only at the end of the file). */
CB_API CbStatus CB_CALL CbPlatform_ReadFile(CbPlatformFileHandle file, uint64_t offset, void* buffer, size_t size,
                                            size_t* bytesRead);
CB_API CbStatus CB_CALL CbPlatform_CloseFile(CbPlatformFileHandle file);

/* The file names of the parts that are linked into the running program instead of lying beside it ("Core.dll"), by number; null after the last,
   and for a program without any. CbPlatform_LoadModule gives the program itself for one of them when there is no such file. */
CB_API const char* CB_CALL CbPlatform_GetProgramPart(uint32_t index);

/* Loads a DLL (or shared object) by UTF-8 path, and finds an exported function in it. */
CB_API CbStatus CB_CALL CbPlatform_LoadModule(const char* path, CbPlatformModuleHandle* module);
CB_API CbStatus CB_CALL CbPlatform_GetModuleSymbol(CbPlatformModuleHandle module, const char* name, void** address);
CB_API CbStatus CB_CALL CbPlatform_UnloadModule(CbPlatformModuleHandle module);
/* Keeps the module that holds `address` (a function or a variable of it) loaded until the process ends. */
CB_API CbStatus CB_CALL CbPlatform_KeepModuleLoaded(const void* address);

/* The folder of the running program, UTF-8, without a trailing separator. `required` gets the size the path needs
   with its terminator; CB_STATUS_BUFFER_TOO_SMALL when `capacity` is less. */
CB_API CbStatus CB_CALL CbPlatform_GetProgramFolder(char* path, size_t capacity, size_t* required);

/* The `index`-th file (from 0, in name order) in `folder` matching `pattern` ('*' and '?' wildcards); its name only.
   CB_STATUS_NO_MORE_ENTRIES past the last; `required` as above. */
CB_API CbStatus CB_CALL CbPlatform_FindFiles(const char* folder, const char* pattern, uint32_t index, char* name,
                                             size_t capacity, size_t* required);

#define CB_RUN_OWN_ARGUMENTS 1u /* after `arguments`, the arguments this program was given, exactly as they were typed */
#define CB_RUN_DETACHED 2u      /* without a console and without waiting; `exitCode` is not written */

/* Runs a program (a UTF-8 path, or a name the system finds) on this program's console and waits for it. `arguments` is
   command-line text, or null. */
CB_API CbStatus CB_CALL CbPlatform_RunProgram(const char* program, const char* arguments, uint32_t flags,
                                              uint32_t* exitCode);

CB_EXTERN_C_END

#endif /* CB_PLATFORM_H */
