/* CbPlatform.h: Platform.dll, the HAL. Every other component reaches the operating system only through these. */
#ifndef CB_PLATFORM_H
#define CB_PLATFORM_H

#include "CbAbi.h"
#include "CbStatus.h"

CB_EXTERN_C_BEGIN

typedef struct CbPlatformInfo {
    uint32_t size;            /* the caller sets sizeof(CbPlatformInfo): newer fields are added at the end */
    uint32_t pointerBits;     /* 32 or 64 */
    uint32_t processorCount;
    char operatingSystem[32]; /* "Windows", "Linux", ... */
} CbPlatformInfo;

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

/* Loads a DLL (or shared object) by UTF-8 path, and finds an exported function in it. */
CB_API CbStatus CB_CALL CbPlatform_LoadModule(const char* path, CbPlatformModuleHandle* module);
CB_API CbStatus CB_CALL CbPlatform_GetModuleSymbol(CbPlatformModuleHandle module, const char* name, void** address);
CB_API CbStatus CB_CALL CbPlatform_UnloadModule(CbPlatformModuleHandle module);

/* The folder of the running program, UTF-8, without a trailing separator. `required` gets the size the path needs
   with its terminator; CB_STATUS_BUFFER_TOO_SMALL when `capacity` is less. */
CB_API CbStatus CB_CALL CbPlatform_GetProgramFolder(char* path, size_t capacity, size_t* required);

/* The `index`-th file (from 0, in name order) in `folder` matching `pattern` ('*' and '?' wildcards); its name only.
   CB_STATUS_NO_MORE_ENTRIES past the last; `required` as above. */
CB_API CbStatus CB_CALL CbPlatform_FindFiles(const char* folder, const char* pattern, uint32_t index, char* name,
                                             size_t capacity, size_t* required);

CB_EXTERN_C_END

#endif /* CB_PLATFORM_H */
