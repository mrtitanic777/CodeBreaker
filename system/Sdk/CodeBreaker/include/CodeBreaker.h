/* CodeBreaker.h: the SDK. A program includes this one header and links CodeBreaker.lib. */
#ifndef CODEBREAKER_H
#define CODEBREAKER_H

#include "CbCore.h"

CB_EXTERN_C_BEGIN

/* Starts the system; every CbSdk_Start is matched by a CbSdk_Stop. */
CbStatus CbSdk_Start(void);
CbStatus CbSdk_Stop(void);

/* "CB_STATUS_OBJECT_NAME_NOT_FOUND" for that code: a static string, never freed. */
const char* CbSdk_GetStatusName(CbStatus status);

/* Called for each object a walk visits, with its full path, what CbCore_QueryObject says of it and its depth below
   the walk's start (0 for the start). Return 0 to go on, anything else to stop the walk. */
typedef int (*CbSdkVisitor)(void* context, const char* path, const CbObjectInfo* info, uint32_t depth);

/* Visits `path` and everything under it to `maximumDepth` levels below it, depth first, children in name order. */
CbStatus CbSdk_WalkNamespace(const char* path, uint32_t maximumDepth, CbSdkVisitor visitor, void* context);

CB_EXTERN_C_END

#endif /* CODEBREAKER_H */
