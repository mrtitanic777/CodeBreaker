/* CodeBreaker.h: the SDK. A program includes this one header and links CodeBreaker.lib. */
#ifndef CODEBREAKER_H
#define CODEBREAKER_H

#include "CbCore.h"

CB_EXTERN_C_BEGIN

/* Starts the system and loads every driver beside the program (CbSdk_LoadDrivers on the program's folder); every
   CbSdk_Start is matched by a CbSdk_Stop. */
CbStatus CbSdk_Start(void);
CbStatus CbSdk_Stop(void);

/* Loads every driver DLL in `folder` (Formats.*.dll); `loaded` gets how many loaded. A DLL that is already loaded
   or will not load is skipped. */
CbStatus CbSdk_LoadDrivers(const char* folder, uint32_t* loaded);

/* "CB_STATUS_OBJECT_NAME_NOT_FOUND" for that code: a static string, never freed. */
const char* CbSdk_GetStatusName(CbStatus status);

/* Called for each object a walk visits, with its full path, what CbCore_QueryObject says of it and its depth below
   the walk's start (0 for the start). Return 0 to go on, anything else to stop the walk. */
typedef int (*CbSdkVisitor)(void* context, const char* path, const CbObjectInfo* info, uint32_t depth);

/* Visits `path` and everything under it to `maximumDepth` levels below it, depth first, children in name order. */
CbStatus CbSdk_WalkNamespace(const char* path, uint32_t maximumDepth, CbSdkVisitor visitor, void* context);

/* ---- processors ------------------------------------------------------------------------------------------------
   Every processor CodeBreaker reads, through its one disassembler (the Source subsystem's table: x86 and each CPU's
   SLEIGH description). A processor is named by its name or any alias ("z80", "gb", "ppc", "x86-32", "arm64"). */

#define CB_PROCESSOR_BIG_ENDIAN ((uint32_t)0x00000001)

typedef struct CbProcessorInfo {
    uint32_t size;      /* the caller sets sizeof(CbProcessorInfo) */
    uint32_t flags;     /* CB_PROCESSOR_* */
    char name[32];      /* "z80", "x86-32" */
    char aliases[160];  /* the other names it answers to, comma-separated */
    char summary[160];  /* what it is and where it runs */
} CbProcessorInfo;

/* The index-th processor; CB_STATUS_NO_MORE_ENTRIES past the last. */
CbStatus CbSdk_EnumerateProcessors(uint32_t index, CbProcessorInfo* info);

/* Called for each instruction a disassembly reads: its address, its bytes and its text (bytes that are no instruction
   come as a data line). Return 0 to go on, anything else to stop. */
typedef int (*CbSdkInstructionVisitor)(void* context, uint64_t address, const uint8_t* bytes, size_t length,
                                       const char* text);

/* Reads `count` instructions (0: all) of `bytes`, the first at `address`, as `processor` does.
   CB_STATUS_OBJECT_NAME_NOT_FOUND when no processor has that name; CB_STATUS_IO_ERROR when its description cannot be
   read. */
CbStatus CbSdk_Disassemble(const char* processor, const uint8_t* bytes, size_t size, uint64_t address, uint32_t count,
                           CbSdkInstructionVisitor visitor, void* context);

CB_EXTERN_C_END

#endif /* CODEBREAKER_H */
