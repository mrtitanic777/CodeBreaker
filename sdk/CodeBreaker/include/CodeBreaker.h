/* CodeBreaker.h: the SDK. A program includes this one header and links CodeBreaker.lib. */
#ifndef CODEBREAKER_H
#define CODEBREAKER_H

#include "CbBuild.h"
#include "CbCache.h"
#include "CbCore.h"
#include "CbDecompiler.h"
#include "CbEmulator.h"
#include "CbKnowledge.h"
#include "CbVerify.h"

CB_EXTERN_C_BEGIN

/* Starts the system and loads every driver beside the program (CbSdk_LoadDrivers on the program's folder); every
   CbSdk_Start is matched by a CbSdk_Stop. */
CB_API CbStatus CbSdk_Start(void);
CB_API CbStatus CbSdk_Stop(void);

/* Loads every driver DLL in `folder`: first the ones a person added (every DLL in its folder Addons), then Formats.*.dll;
   `loaded` gets how many loaded. A DLL that is already loaded, that is no driver or that will not load is skipped. */
CB_API CbStatus CbSdk_LoadDrivers(const char* folder, uint32_t* loaded);

/* "CB_STATUS_OBJECT_NAME_NOT_FOUND" for that code: a static string, never freed. */
CB_API const char* CbSdk_GetStatusName(CbStatus status);

/* Called for each object a walk visits, with its full path, what ObQueryObject says of it and its depth below
   the walk's start (0 for the start). Return 0 to go on, anything else to stop the walk. */
typedef int (*CbSdkVisitor)(void* context, const char* path, const CbObjectInfo* info, uint32_t depth);

/* Visits `path` and everything under it to `maximumDepth` levels below it, depth first, children in name order. */
CB_API CbStatus CbSdk_WalkNamespace(const char* path, uint32_t maximumDepth, CbSdkVisitor visitor, void* context);

CB_EXTERN_C_END

#endif /* CODEBREAKER_H */
